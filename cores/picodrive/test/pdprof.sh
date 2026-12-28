#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/pdprof.sh BINARY ROM [frogbench args...]
#   Steady-state per-function cost of a frogbench binary under qemu-user:
#   instructions (tools/plugins/allblocks.c, as the old qprof.sh) and D/I
#   cache misses (the cache plugin with the SF2000's 32 KiB 2-way 32-byte
#   line I and D caches, per-address miss lists folded per function), each
#   as the difference of a WARMUP+FRAMES run and a WARMUP+0 run, so ROM
#   load and warm-up (and PicoDrive's 360-frame idle-detector delay, with
#   the default WARMUP=400) are excluded.  Prints per function, sorted by
#   modelled cycles:
#     insns/frame dmiss/frame imiss/frame cycles/frame share name
#   with cycles = 2.6*insns + 147*Dmiss + 25*Imiss (the device model), and
#   a TOTAL line.  TOP (default 40) limits the rows.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
BIN=$1; ROM=$2; shift 2
QEMU=${QEMU:-$FROG2000/build/in/qemu-user/inst/bin/qemu-mipsel}
CACHE=${PLUG:-$FROG2000/build/in/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so}
BLOCKS=${BLOCKS:-$(cd "$(dirname "$0")/../../.." && pwd)/tools/plugins/liballblocks.so}
NM=${NM:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-nm}
WARMUP=${WARMUP:-400}; FRAMES=${FRAMES:-600}; TOP=${TOP:-40}
CARGS="dcachesize=32768,dassoc=2,dblksize=32,icachesize=32768,iassoc=2,iblksize=32,evict=lru,limit=1000000"
T=$(mktemp -d "${PDTMP:-$FROG2000/build/out/small}/pdprof.XXXXXX"); trap 'rm -rf "$T"' EXIT
# two QEMU instances at a time (the machine is shared)
for f in 0 "$FRAMES"; do
	"$QEMU" -cpu 24Kc -plugin "$BLOCKS" -d plugin -D "$T/b$f" "$BIN" "$ROM" \
		--warmup="$WARMUP" --frames="$f" --nohash "$@" > /dev/null 2>&1 &
	"$QEMU" -cpu 24Kc -plugin "$CACHE,$CARGS" -d plugin -D "$T/c$f" "$BIN" "$ROM" \
		--warmup="$WARMUP" --frames="$f" --nohash "$@" > /dev/null 2>&1 &
	wait
done
"$NM" -n --defined-only "$BIN" | awk '$2 ~ /^[tTwW]$/ {print $1, $3}' > "$T/syms"
# insns per function, per run
for f in 0 "$FRAMES"; do
	gawk -F', *' 'NR==FNR { addr[NR]=strtonum("0x"$0); split($0,a," "); name[NR]=a[2]; n=NR; next }
		/^0x/ { pc=strtonum($1); ins=$3*$4
			lo=1; hi=n; while (lo<hi) { mid=int((lo+hi+1)/2); if (addr[mid]<=pc) lo=mid; else hi=mid-1 }
			f[name[lo]]+=ins }
		END { for (k in f) print "I", k, f[k] }' "$T/syms" "$T/b$f" > "$T/i$f"
	awk '/^address, data misses/ { m = "D"; next } /^address, fetch misses/ { m = "F"; next }
		m && /^0x/ { fn = $2; gsub(/[(),]/, "", fn); v = $3; gsub(/,/, "", v); s[m " " fn] += v }
		END { for (k in s) print k, s[k] }' "$T/c$f" > "$T/m$f"
done
cat "$T/i0" "$T/m0" | sed 's/^/0 /' > "$T/all"
cat "$T/i$FRAMES" "$T/m$FRAMES" | sed 's/^/1 /' >> "$T/all"
awk -v N="$FRAMES" -v TOP="$TOP" '
	{ v = ($1 == 1 ? 1 : -1) * $4; k = $3; fn[k] = 1
	  if ($2 == "I") ins[k] += v; else if ($2 == "D") dm[k] += v; else im[k] += v }
	END {
		for (k in fn) { c[k] = 2.6 * ins[k] + 147 * dm[k] + 25 * im[k]; tot += c[k]
			ti += ins[k]; td += dm[k]; tf += im[k] }
		n = 0; for (k in fn) order[++n] = k
		# sort by cycles (simple insertion sort; a few thousand entries)
		for (i = 2; i <= n; i++) { x = order[i]; j = i - 1
			while (j > 0 && c[order[j]] < c[x]) { order[j + 1] = order[j]; j-- }
			order[j + 1] = x }
		printf "%10s %8s %8s %11s %6s %s\n", "insns/f", "dmiss/f", "imiss/f", "cycles/f", "share", "function"
		for (i = 1; i <= n && i <= TOP; i++) { k = order[i]
			printf "%10.0f %8.1f %8.1f %11.0f %5.1f%% %s\n", ins[k] / N, dm[k] / N, im[k] / N, c[k] / N, 100 * c[k] / tot, k }
		printf "%10.0f %8.1f %8.1f %11.0f %5.1f%% TOTAL\n", ti / N, td / N, tf / N, tot / N, 100
	}' "$T/all"
