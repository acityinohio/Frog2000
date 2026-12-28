#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""trace_compare.py: first divergence between two Frog2000 Snes9x traces.

  trace_compare.py A.dig B.dig
      Digest files (SNES_TRACE=PATH, -DCPU_TRACE builds).  Reports the first
      frame whose 65816/SA-1 stream differs, the first SPC700 chunk that
      differs, and the first frame whose video or audio output differs.  If
      A.dig.cpu / B.dig.cpu (SNES_TRACE_FRAMES) or A.dig.apu / B.dig.apu
      (SNES_TRACE_APU) exist, they are compared record by record and the
      first differing record is reported with its frame, instruction index
      and field, plus the records leading up to it.
  trace_compare.py --cpu A.cpu B.cpu | --apu A.apu B.apu
      Only the detail files.
  --json   one JSON object on the last line (for scripts)
  --context N   records of context (default 12)

Exit status: 0 identical, 1 divergence, 2 usage or input error.
Record formats: source/frogos_trace.h in the patched tree
(cores/snes9x2005/patches/0003-cpu-trace.patch).
"""
import json
import struct
import sys

INSN_TYPES = {0x01: 'insn', 0x02: 'int', 0x03: 'sa1-insn', 0x04: 'sa1-int'}
BUS_TYPES = {0x10: 'rd8', 0x11: 'rd16', 0x12: 'wr8', 0x13: 'wr16',
             0x18: 'sa1-rd8', 0x19: 'sa1-rd16', 0x1a: 'sa1-wr8', 0x1b: 'sa1-wr16'}
APU_TYPES = {0x20: 'apu-insn', 0x28: 'apu-rd', 0x29: 'apu-wr', 0x7e: 'apu-mark'}


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def decode_cpu(w):
    t = w[0] >> 24
    if t in INSN_TYPES:
        p = (w[1] >> 16) & 0x1ff
        return t, [('kind', INSN_TYPES[t]), ('PB', (w[0] >> 16) & 0xff), ('PC', w[0] & 0xffff),
                   ('op', w[1] & 0xff), ('DB', (w[1] >> 8) & 0xff), ('P', p & 0xff), ('E', p >> 8),
                   ('A', w[2] & 0xffff), ('X', w[2] >> 16), ('Y', w[3] & 0xffff), ('S', w[3] >> 16),
                   ('D', w[4] & 0xffff), ('OpenBus', (w[4] >> 16) & 0xff), ('WAI', w[4] >> 24),
                   ('Cycles', s32(w[5])), ('V_Counter', s32(w[6])), ('Flags', w[7])]
    if t in BUS_TYPES:
        return t, [('kind', BUS_TYPES[t]), ('addr', w[0] & 0xffffff), ('value', w[1]),
                   ('Cycles', s32(w[2]))]
    if t == 0x7f:
        return t, [('kind', 'frame'), ('frame', w[1])]
    return t, [('kind', 'type%02x' % t)] + [('w%d' % i, x) for i, x in enumerate(w)]


def decode_apu(w):
    t = w[0] >> 24
    if t == 0x20:
        return t, [('kind', 'apu-insn'), ('PC', w[0] & 0xffff), ('op', (w[2] >> 8) & 0xff),
                   ('A', w[1] & 0xff), ('Y', (w[1] >> 8) & 0xff), ('X', (w[1] >> 16) & 0xff),
                   ('S', w[1] >> 24), ('P', w[2] & 0xff), ('Cycles', s32(w[3]))]
    if t in (0x28, 0x29):
        return t, [('kind', APU_TYPES[t]), ('addr', w[0] & 0xffff), ('value', w[1]),
                   ('Cycles', s32(w[2]))]
    if t == 0x7e:
        return t, [('kind', 'apu-mark'), ('index', w[1] | (w[2] << 32)), ('frame', w[3])]
    return t, [('kind', 'type%02x' % t)] + [('w%d' % i, x) for i, x in enumerate(w)]


def fmt(fields):
    out = []
    for k, v in fields:
        if k == 'kind':
            out.append('%-8s' % v)
        elif k in ('Cycles', 'V_Counter', 'frame', 'index', 'WAI', 'E'):
            out.append('%s=%d' % (k, v))
        elif k in ('PB', 'DB', 'op', 'P', 'OpenBus', 'S') and v < 0x100:
            out.append('%s=%02x' % (k, v))
        elif k == 'addr':
            out.append('%s=%06x' % (k, v))
        else:
            out.append('%s=%04x' % (k, v))
    return ' '.join(out)


def records(path, kind):
    """Yield (words, decoded) for every record of a detail file."""
    data = open(path, 'rb').read()
    n = len(data) // 4
    words = struct.unpack('<%dI' % n, data[:n * 4])
    i = 0
    while i < n:
        t = words[i] >> 24
        size = 8 if (kind == 'cpu' and t in INSN_TYPES) else 4
        w = words[i:i + size]
        if len(w) < size:
            break
        yield w, (decode_cpu(w) if kind == 'cpu' else decode_apu(w))
        i += size


def compare_detail(pa, pb, kind, ctx):
    ga, gb = records(pa, kind), records(pb, kind)
    hist = []
    frame = None
    insn = -1          # instruction index within the frame (CPU) / global (APU)
    apu_index = None
    nrec = 0
    while True:
        ra, rb = next(ga, None), next(gb, None)
        if ra is None and rb is None:
            return None, nrec
        same = ra is not None and rb is not None and (
            ra[0][:3] == rb[0][:3] if (kind == 'apu' and ra[0][0] >> 24 == 0x7e) else ra[0] == rb[0])
        if not same:
            res = {'stream': kind, 'record': nrec}
            if kind == 'cpu':
                res.update(frame=frame, insn_in_frame=insn)
            else:
                res.update(apu_insn=apu_index)
            if ra is None or rb is None:
                res['field'] = 'end-of-stream'
                res['a'] = fmt(ra[1][1]) if ra else '<end>'
                res['b'] = fmt(rb[1][1]) if rb else '<end>'
            else:
                fa, fb = dict(ra[1][1]), dict(rb[1][1])
                if fa['kind'] != fb['kind']:
                    diff = ['kind']
                else:
                    diff = [k for k, _ in ra[1][1] if fa.get(k) != fb.get(k)]
                res['field'] = ','.join(diff)
                res['values'] = {k: [fa.get(k), fb.get(k)] for k in diff}
                res['a'] = fmt(ra[1][1])
                res['b'] = fmt(rb[1][1])
            res['context'] = [fmt(h) for h in hist[-ctx:]]
            # the record being executed when it diverged (for bus records)
            return res, nrec
        t, f = ra[1]
        if kind == 'cpu':
            if t == 0x7f:
                frame = dict(f)['frame']
                insn = -1
            elif t in (0x01, 0x03):
                insn += 1
        else:
            if t == 0x7e:
                apu_index = dict(f)['index'] - 1
            elif t == 0x20:
                apu_index = 0 if apu_index is None else apu_index + 1
        hist.append(f)
        if len(hist) > 4 * ctx:
            del hist[:-ctx]
        nrec += 1


def parse_digest(path):
    frames, chunks, end = {}, {}, None
    for line in open(path):
        p = line.split()
        if not p or p[0] == '#':
            continue
        kv = dict(x.split('=', 1) for x in p[1:] if '=' in x)
        if p[0] == 'F':
            frames[int(kv['frame'])] = kv
        elif p[0] == 'A':
            chunks[int(kv['chunk'])] = kv
        elif p[0] == 'E':
            end = kv
    return frames, chunks, end


def compare_digests(pa, pb):
    fa, ca, ea = parse_digest(pa)
    fb, cb, eb = parse_digest(pb)
    res = {'frames_a': len(fa), 'frames_b': len(fb)}
    cpu_keys = ('cpu_insns', 'cpu_ints', 'sa1_insns', 'events', 'cpu')
    for f in sorted(set(fa) | set(fb)):
        a, b = fa.get(f), fb.get(f)
        if a is None or b is None:
            res.setdefault('cpu_frame', f)
            res.setdefault('cpu_detail', 'frame missing in ' + ('A' if a is None else 'B'))
            break
        if 'cpu_frame' not in res:
            d = [k for k in cpu_keys if a[k] != b[k]]
            if d:
                res['cpu_frame'] = f
                res['cpu_detail'] = ' '.join('%s=%s/%s' % (k, a[k], b[k]) for k in d)
        if 'video_frame' not in res and a['video'] != b['video']:
            res['video_frame'] = f
        if 'audio_frame' not in res and (a['audio'] != b['audio'] or a['audio_frames'] != b['audio_frames']):
            res['audio_frame'] = f
    for c in sorted(set(ca) | set(cb)):
        a, b = ca.get(c), cb.get(c)
        if a is None or b is None or a['apu'] != b['apu'] or a['insns'] != b['insns']:
            src = a or b
            res['apu_chunk'] = c
            res['apu_first'] = int(src['first'])
            res['apu_insns'] = int(src['insns'])
            res['apu_frame'] = min(int(x['frame']) for x in (a, b) if x)
            break
    return res


def main(argv):
    ctx, js, mode, files = 12, False, None, []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--json':
            js = True
        elif a == '--context':
            i += 1
            ctx = int(argv[i])
        elif a in ('--cpu', '--apu'):
            mode = a[2:]
        else:
            files.append(a)
        i += 1
    if len(files) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    out = {}
    diverged = False
    if mode:
        r, n = compare_detail(files[0], files[1], mode, ctx)
        out[mode + '_records_compared'] = n
        if r:
            out[mode + '_divergence'] = r
            diverged = True
    else:
        d = compare_digests(files[0], files[1])
        out['digest'] = d
        diverged = any(k in d for k in ('cpu_frame', 'apu_chunk', 'video_frame', 'audio_frame')) \
            or d['frames_a'] != d['frames_b']
        import os
        for kind in ('cpu', 'apu'):
            a, b = files[0] + '.' + kind, files[1] + '.' + kind
            if os.path.exists(a) and os.path.exists(b):
                r, n = compare_detail(a, b, kind, ctx)
                out[kind + '_records_compared'] = n
                if r:
                    out[kind + '_divergence'] = r
                    diverged = True
    # human-readable report
    d = out.get('digest')
    if d:
        print('frames: A=%d B=%d' % (d['frames_a'], d['frames_b']))
        if 'cpu_frame' in d:
            print('65816/SA-1 stream: first difference in frame %d (%s)' % (d['cpu_frame'], d['cpu_detail']))
        else:
            print('65816/SA-1 stream: identical')
        if 'apu_chunk' in d:
            print('SPC700 stream: first difference in chunk %d (instructions %d..%d, closed in frame %d)' % (
                d['apu_chunk'], d['apu_first'], d['apu_first'] + d['apu_insns'] - 1, d['apu_frame']))
        else:
            print('SPC700 stream: identical')
        print('video: ' + ('first difference in frame %d' % d['video_frame'] if 'video_frame' in d else 'identical'))
        print('audio: ' + ('first difference in frame %d' % d['audio_frame'] if 'audio_frame' in d else 'identical'))
    for kind in ('cpu', 'apu'):
        if kind + '_records_compared' not in out:
            continue
        r = out.get(kind + '_divergence')
        if not r:
            print('%s detail: %d records identical' % (kind, out[kind + '_records_compared']))
            continue
        if kind == 'cpu':
            print('cpu detail: DIVERGES at frame %s, instruction %s of the frame (record %d), field %s' % (
                r.get('frame'), r.get('insn_in_frame'), r['record'], r['field']))
        else:
            print('apu detail: DIVERGES at SPC700 instruction %s (record %d), field %s' % (
                r.get('apu_insn'), r['record'], r['field']))
        for c in r['context']:
            print('    ' + c)
        print('  A ' + r['a'])
        print('  B ' + r['b'])
    if js:
        print(json.dumps(out, sort_keys=True))
    return 1 if diverged else 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, KeyError, ValueError) as e:
        print('trace_compare: %s' % e, file=sys.stderr)
        sys.exit(2)
