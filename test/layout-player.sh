#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout-player.sh [-a CORE_ARCHIVE] [-m] OLD NEW
# layout-player.sh -w [-a CORE_ARCHIVE] LINK > REFERENCE
#
# Where a change of the player or of libfrog puts the core in the caches:
# the SF2000's L1 caches repeat every 8 KiB, so the same core code can lose
# up to 0.4 ms a frame when it, its data or its stack only sits elsewhere.
# OLD and NEW are two device links of one player with one core archive,
# unstripped (player/frog2000-CORE.debug).  OLD may also be a reference that
# -w wrote from a link: main()'s frame, the image end and the place of every
# function and object of the core (test/layout/snes9x2005.ref, the
# Super NES core before ours).  Checked:
#   1  main()'s stack frame (its first `addiu sp,sp,-N`) is equal: the
#      core's stack sits right below it
#   2  every function and object of the core archive has the same address
#      modulo 8 KiB
#   3  so has the page-rounded image end: the kernel puts the 128 KiB stack
#      right after it (fs/binfmt_elf_nommu.c)
#   -a FILE  the core archive (default $OUT/cores/CORE.a, CORE from the
#            name of NEW)
#   -m       only 1 (layout-gate.sh, all six players; 2 and 3 are to compare two links)
# Exit 0: all equal.  1: a difference, per section with how far it moved.
# 2: the two cannot be compared (not two links of one core).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=${TC}/bin/mipsel-unknown-linux-uclibc-
OUT=${FROG2000_OUT:-$FROG2000/build/out}
usage() { echo "usage: layout-player.sh [-a CORE_ARCHIVE] [-m] OLD NEW" >&2; exit 2; }
A='' MAIN=0 WRITE=0
while getopts a:mw o; do
	case $o in
	a) A=$OPTARG ;;
	m) MAIN=1 ;;
	w) WRITE=1 ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
[ $WRITE = 0 ] || { [ $# = 1 ] || usage; set -- "$1" "$1"; }
[ $# = 2 ] || usage
for f in "$1" "$2"; do
	[ -f "$f" ] || { echo "layout-player.sh: no $f" >&2; exit 2; }
done
CORE=$(basename "$2" .debug)
CORE=${CORE#frog2000-}
[ -n "$A" ] || A=$OUT/cores/$CORE.a
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
rc=0

isref() { [ "$(head -c 18 "$1" | tr -d '\0')" = "# layout reference" ]; }
frame() {
	! isref "$1" || { sed -n 's/^frame //p' "$1"; return; }
	"${X}objdump" -d --no-show-raw-insn --disassemble=main "$1" |
		sed -n 's/.*addiu[ \t]*sp,sp,-\([0-9][0-9]*\).*/\1/p' | head -n 1
}
o=$(frame "$1") n=$(frame "$2")
[ -n "$o" ] && [ -n "$n" ] || { echo "layout-player.sh: no main() with a stack frame" >&2; exit 2; }
if [ $WRITE = 1 ]; then
	:
elif [ "$o" = "$n" ]; then
	echo "ok   $CORE: main's stack frame $n bytes"
else
	echo "FAIL $CORE: main's stack frame $o -> $n bytes"
	rc=1
fi
[ $MAIN = 0 ] || exit $rc

[ -f "$A" ] || { echo "layout-player.sh: no core archive $A" >&2; exit 2; }
"${X}readelf" -sW "$A" > "$T/core"
for k in 1 2; do
	if isref "$1"; then cp "$1" "$T/ref$k"; shift; continue; fi
	"${X}readelf" -sW "$1" > "$T/sym$k"
	"${X}readelf" -SW "$1" > "$T/sec$k"
	"${X}readelf" -lW "$1" > "$T/seg$k"
	shift
done
python3 -I - "$T" "$CORE" $WRITE "$n" <<'P' || rc=$?
import collections, os, re, sys
T, core, write, frame = sys.argv[1:5]
MOD = 8192

def symbols(path):
    """(file, name, bind, type, size, value, section index) of every defined
    function and object; file: the source a local symbol belongs to."""
    f = ''
    for l in open(path, errors='replace'):
        p = l.split()
        if len(p) < 7 or not p[0].endswith(':') or not p[0][:-1].isdigit():
            if l.startswith('File:'):
                f = ''
            continue
        value, size, kind, bind, idx = int(p[1], 16), int(p[2], 0), p[3], p[4], p[6]
        name = p[7] if len(p) > 7 else ''
        if kind == 'FILE':
            f = name
        elif kind in ('FUNC', 'OBJECT') and idx not in ('UND', 'ABS', 'COM') and size:
            yield (f if bind == 'LOCAL' else '', name, bind, kind, size, value, idx)
        elif kind == 'OBJECT' and idx == 'COM':
            yield ('', name, bind, kind, size, value, idx)

own = {(f, n) for f, n, *_ in symbols(T + '/core')}

def link(k):
    if os.path.exists(T + '/ref%d' % k):
        got, end = collections.defaultdict(list), 0
        for l in open(T + '/ref%d' % k):
            p = l.rstrip('\n').split('\t')
            if len(p) == 6:
                got[p[4], p[5], p[2]].append((int(p[0], 16), int(p[1]), p[3]))
            elif l.startswith('end '):
                end = int(l.split()[1], 16)
        return got, end
    secs = {}
    for l in open(T + '/sec%d' % k):
        m = re.match(r'\s*\[\s*(\d+)\]\s+(\S+)', l)
        if m:
            secs[m.group(1)] = m.group(2)
    got = collections.defaultdict(list)
    for f, n, bind, kind, size, value, idx in symbols(T + '/sym%d' % k):
        if (f, n) in own:
            got[f, n, kind].append((value, size, secs.get(idx, idx)))
    for v in got.values():
        v.sort()
    end = 0
    for l in open(T + '/seg%d' % k):
        p = l.split()
        if p and p[0] == 'LOAD':
            end = max(end, int(p[2], 16) + int(p[5], 16))
    return got, end

(a, ea), (b, eb) = link(1), link(2)
if write == '1':
    print('# layout reference of %s, written by test/layout-player.sh -w' % core)
    print('# address, size, kind, section, file (local symbols), name')
    print('frame %s\nend 0x%x' % (frame, eb))
    for (f, n, kind), v in sorted(b.items(), key=lambda x: x[1]):
        for value, size, sec in v:
            print('%x\t%d\t%s\t%s\t%s\t%s' % (value, size, kind, sec, f, n))
    sys.exit(0)
na, nb = sum(map(len, a.values())), sum(map(len, b.values()))
if not na or not own:
    print('layout-player.sh: no symbol of the core archive in the links')
    sys.exit(2)
odd = [k for k in sorted(set(a) | set(b))
       if [x[1:] for x in a.get(k, [])] != [x[1:] for x in b.get(k, [])]]
if odd:
    print('layout-player.sh: not two links of one core: %d symbols differ in number, size or '
          'section, first: %s' % (len(odd), ', '.join(k[1] for k in odd[:5])))
    sys.exit(2)
moved = collections.defaultdict(collections.Counter)
total = collections.Counter()
first = {}
for k in a:
    for x, y in zip(a[k], b[k]):
        total[x[2]] += 1
        d = (y[0] - x[0]) % MOD
        if d:
            moved[x[2]][d] += 1
            first.setdefault(x[2], (x[0], k[1]))
            first[x[2]] = min(first[x[2]], (x[0], k[1]))
rc = 0
for s in sorted(total):
    if moved[s]:
        rc = 1
        print('FAIL %s: %s: %d of %d core symbols moved modulo 8 KiB, by %s; first %s' % (
            core, s, sum(moved[s].values()), total[s],
            ', '.join('+%d (%d)' % x for x in moved[s].most_common(3)), first[s][1]))
    else:
        print('ok   %s: %s: %d core symbols in place' % (core, s, total[s]))
pa, pb = (-(-e // 4096) * 4096 for e in (ea, eb))
if (pa - pb) % MOD:
    rc = 1
print('%s %s: page-rounded image end 0x%x -> 0x%x, modulo 8 KiB %d -> %d' % (
    'ok  ' if (pa - pb) % MOD == 0 else 'FAIL', core, pa, pb, pa % MOD, pb % MOD))
sys.exit(rc)
P
exit $rc
