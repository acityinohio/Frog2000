#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gsujit.sh rows [FRAMES]   the translator ROMs (gsujitrom.py: fuzz, budget, edge, high,
#                                wrap, ramcode, top, alu, span, fill, memo, rand) and the flush sequences (gsujitseq.c) under the sliced
#                                check, with the stress policy (gsujit-s) and the shipped one with
#                                a small cache and a short profile (gsujit-p); and the bound row: the thrash
#                                ROM for 3,600 frames with the shipped policy and a code area too small for it (gsujit-b), where the
#                                bound must hold: a fresh start of the full area at most every 300 frames, no build while it waits,
#                                and at most 24 cacheflush() calls in any frame; and that a reset releases it
# test/gsujit.sh mut [NAME...]   the mutants of gsujitmut.py on the stress build: each must fail a
#                                row, the first one found is named (noflush: icoh; selftest: must pass with no block built)
#                                (span_*, fill_*: the loop helpers; memo_*: patch 0028, judged by the video,
#                                audio and state hashes of the memo ROM against the build without the mutation)
# test/gsujit.sh icoh            the strict icoh plugin (qemu-hc15xx/plugins/icoh.c + gsujiticoh.patch, or
#                                $ICOH) on both builds' rows: no word executed that was written and
#                                not flushed, no opcode the HC15xx lacks, no ext or ins behind which it could mix up a register
# test/gsujit.sh strict [NAME] [FRAMES]   the final build itself (default snes9x2005) under the strict plugin on the
#                                translator ROMs and, with STATES=FILE (lines "KEY|ROM|frogbench options"), on
#                                private states: 0 violations, and every flushed range well formed (gsujitdump.py)
# test/gsujit.sh tabs FROGBENCH...   the empty probe table lies inside gsu_jit_tabs, no word of the tables can be a ROM
#                                address, and no relocation touches them
# test/gsujit.sh fail [NAME]     the final build's archive (NAME, default snes9x2005) in a frogbench whose
#                                mmap2 or cacheflush fails (gsujitfail.c, GSUJIT_FAIL): same hashes as
#                                without the failure, and core_stats must say why the translator is off
# test/gsujit.sh gen [TREE]    regenerate gsu_core.S and gsu_jit_gen.h (cores/snes9x2005/gen/gsu/gen_gsu.py --jit) and
#                                compare them with the built tree's ([TREE], default the final build)
# test/gsujit.sh pad FROGBENCH   the -DGSU_JIT_PAD=N that makes the translator's sections a whole
#                                number of 8 KiB cache ways in that (ordered) frogbench
# test/gsujit.sh hash BASE FINAL [FRAMES]   the translator ROMs (video and audio hash) and runs that
#                                save and reload every 7th frame, FINAL against BASE.  With
#                                STATES=FILE (lines "ROM|STATE", private) also those states
#                                HEAP=1 with strict or hash: FINAL is linked with the NOMMU allocator stand-in
#                                (layout/icopt/simlink.sh), so the ROM buffer sits where the console puts it; which
#                                blocks are picked depends on its address modulo 512 (the profile's index)
# test/gsujit.sh mmap [NAME]     qemu's strace of the final build: one executable mapping, private, anonymous and
#                                writable, of 108,560 bytes for a Super FX game, none for another game
# In rows, mut and icoh every GSU session runs in random budget slices on the C interpreter and on
# the core under test; all registers, the return value and all GSU RAM are
# compared after each slice (fxinst.c, -DGSU_CHECK_SLICE).  Every row also checks the core's
# "core_stats" line (frogcore_stats) against the builds the row logged.
# The builds here are of the ladder step that has the translator (build.sh RUNG=L2), shipped or not.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
export RUNG=L2
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
ICOH=${ICOH:-}
CHK="-DGSU_CHECK -DGSU_CHECK_SLICE -DGSU_JIT -DGSU_JIT_STATS"
# stress: every session is cut into parts of 64 instructions; every head seen becomes a block at once; a full area starts anew at once
STRESS="$CHK -DGSU_JIT_STRESS -DGSU_JIT_LOOK=64 -DGSU_JIT_EVAL=128 -DGSU_JIT_CALM=2 -DGSU_JIT_MINC=1 -DGSU_JIT_HOTC=1 -DGSU_JIT_NPAT=64"
# small: a code area that is often full, blocks of 48 instructions, short looks
SHIP="$CHK -DGSU_JIT_CACHE=6144 -DGSU_JIT_LOOK=512 -DGSU_JIT_EVAL=512 -DGSU_JIT_CALM=4 -DGSU_JIT_MINC=2 -DGSU_JIT_HOTC=6 -DGSU_JIT_GAP=20"
# the shipped policy itself: the GSU_JIT_ settings of build.sh, without the two pads
BOUND="$CHK $(sed -n 's/^FROG2000_DEFS=${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh" | tr ' ' '\n' | grep '^-DGSU_JIT_' | grep -v PAD= | tr '\n' ' ') -DGSU_JIT_CACHE=10240"
SEEDS=${SEEDS:-1 2 3 4 5 6}
BSEEDS=${BSEEDS:-2 3 4 5 6 7}	# not 1: a program of it ends in bank $76, and Snes9x (upstream) then refuses every later start
RSEEDS=${RSEEDS:-33 34}
S1=${SEEDS%% *}; S2=${SEEDS##* }	# the two fuzz games of the seq row
ROWK="edge high wrap ramcode top alu span fill memo $(for s in $SEEDS; do echo fuzz-$s; done) $(for s in $BSEEDS; do echo budget-$s; done) $(for s in $RSEEDS; do echo rand-$s; done)"
D=$OUT/snes/gsujit; mkdir -p "$D/roms" "$D/mut"
W=${1:-}; [ $# = 0 ] || shift

roms() {
	for k in edge high wrap ramcode top alu span fill memo; do python3 -B "$HERE/test/gsujitrom.py" $k "$D/roms/$k.sfc"; done
	for x in $ROWK; do case $x in *-*) python3 -B "$HERE/test/gsujitrom.py" ${x%-*} "$D/roms/$x.sfc" --seed ${x#*-} ;; esac; done
	python3 -B "$HERE/test/gsujitrom.py" thrash "$D/roms/thrash.sfc"
}
build() {	# NAME DEFS [PATCH]
	VARIANT=$1 DEFS=$2 EXTRA_PATCHES=${3:-} sh "$HERE/build.sh" > "$D/$1.build.log" 2>&1 || { echo "$1: BUILD FAILED"; return 1; }
	seqbin $1 "$OUT/cores/snes9x2005-$1.a"
}
seqbin() {	# NAME ARCHIVE
	F="$(core_flags O2)"
	${X}gcc $F -std=c11 -Wall -Wextra -DSEQ_LIBFROG -I"$LRINC" -I"$FROG2000/lib/include" -c "$HERE/test/gsujitseq.c" -o "$D/seq-$1.o"
	${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$D/seq-$1" "$D/seq-$1.o" "$2" "$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm \
		2>&1 | grep -v 'linking abicalls files with non-abicalls' || true
}
icohbin() {	# build the strict plugin once
	[ -z "$ICOH" ] || return 0
	ICOH=$D/libgsujiticoh.so
	cp "$FROG2000/tools/qemu-hc15xx/plugins/icoh.c" "$D/icoh.c"; patch -s "$D/icoh.c" < "$HERE/test/gsujiticoh.patch"
	cc -O2 -shared -fPIC -Wall -I"$FROG2000/tools/qemu-hc15xx/plugins" -I"${QEMU_INC:-$(dirname "$QEMU")/../include}" $(pkg-config --cflags glib-2.0) "$D/icoh.c" -o "$ICOH.$$" $(pkg-config --libs glib-2.0)
	mv -f "$ICOH.$$" "$ICOH"
}
MEMOSEQ="+15 7:63 s x l +2 s x l +3 s x l +1 s x l +4 s x l +2 s x l +5 s x l +3"	# after memo.sfc: states, and states with a spoilt screen table
heapbin() {	# ARCHIVE: the frogbench with the console's heap -> $D/heap-ARCHIVE
	sh "$HERE/layout/icopt/simlink.sh" "$1" "$D/heap-$1" >/dev/null && rm -f "$D/heap-$1.map" && echo "$D/heap-$1"
}
bname() { case $1 in snes9x2005) echo snes9x2005-frog2000 ;; *) echo "$1" ;; esac; }
sfield() { sed -n "s/^core_stats gsujit \\(.* \\)\\{0,1\\}$2=\\([^ ]*\\).*/\\2/p" "$1" | tail -1; }
stats_ok() {	# OUTPUT BUILDS: is the core_stats line true?
	st=$(sfield "$1" selftest); ac=$(sed -n 's/^core_stats gsujit active=\([01]\) .*/\1/p' "$1" | tail -1)
	case "$st/$ac" in
	ok/1) [ "$2" -gt 0 ] && [ "$(sfield "$1" builds)" = "$2" ] && [ "$(sfield "$1" blocks)" -gt 0 ] ;;
	ok/0) [ "$(sfield "$1" builds)" = "$2" ] && [ "$(sfield "$1" blocks)" = 0 ] ;;
	FAILED/0|no-memory/0|no-flush/0) [ "$2" = 0 ] && [ "$(sfield "$1" fallbacks)" = 1 ] ;;
	*) return 1 ;;
	esac
}
row() {		# NAME KEY COMMAND...: one line, status ok or FAIL
	n=$1; k=$2; shift 2
	o=$D/$n-$k.out; r=0
	timeout "${TIMEOUT:-600}" "$@" > "$o" 2>&1 || r=$?
	g=$(grep -a '^gsucheck sessions=' "$o" | tail -1)
	b=$(grep -a -c '^gsujit build' "$o" || true)
	case "$r $g" in "0 "*mismatches=0) s=ok ;; *) s="FAIL:exit=$r" ;; esac
	[ "$s" != ok ] || stats_ok "$o" "$b" || s=FAIL:core_stats
	# a row must run GSU code to the end: the core must not have locked the GSU out after a few sessions
	case $s-$k in ok-budget-*) mn=1000 ;; ok-fuzz-*) mn=100 ;; *) mn=0 ;; esac
	x=${g#*sessions=}; [ "$s" != ok ] || [ "${x%% *}" -ge $mn ] || s=FAIL:sessions
	echo "$n $k ${g#gsucheck } builds=$b $s"
	[ "$s" = ok ] || [ -z "${FIRST:-}" ] || return 1	# mutants: one failed row is enough
}
rows() {	# NAME FRAMES [plugin log]
	n=$1; f=$2; B=$OUT/bench/qemu/frogbench-snes9x2005-$n; R=$D/roms
	q="$QEMU -cpu 24Kc"
	for k in $ROWK; do
		if [ -n "${LOGS:-}" ]; then	# gsujitseq: frogbench itself flushes its whole image at start
			q="$QEMU -cpu 24Kc -plugin $ICOH -d plugin -D $D/$n-$k.icoh"
			row $n $k $q "$D/seq-$n" "$R/$k.sfc" +$f; continue
		fi
		row $n $k $q "$B" "$R/$k.sfc" --warmup=0 --frames=$f || return 0
	done
	c=$(python3 -B "$HERE/test/gsujitrom.py" cheat "$R/cheat.sfc")
	python3 -B "$HERE/test/gsujitrom.py" cheat "$R/cheat2.sfc" --seed 2 > /dev/null
	# two games at the same addresses in one process, reset, states; a cheat in hot GSU code
	[ -z "${LOGS:-}" ] || q="$QEMU -cpu 24Kc -plugin $ICOH -d plugin -D $D/$n-seq.icoh"
	row $n seq $q "$D/seq-$n" "$R/cheat.sfc" +10 "$R/cheat2.sfc" +10 "$R/fuzz-$S1.sfc" +20 s +7 l +7 "$R/fuzz-$S2.sfc" +20 r +5 "$R/edge.sfc" +10 "$R/fuzz-$S1.sfc" +10 || return 0
	[ -z "${LOGS:-}" ] || q="$QEMU -cpu 24Kc -plugin $ICOH -d plugin -D $D/$n-cheat.icoh"
	row $n cheat $q "$D/seq-$n" "$R/cheat.sfc" +20 c:${c}62 +20 c:${c}53 +20 c:${c}52 +20 || return 0
}
bound() {	# NAME: 3,600 frames: at most 13 fresh starts (hot=), the others put off; no frame with more than 24 flushes
	l=$(TIMEOUT=1800 row $1 thrash "$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-snes9x2005-$1" "$D/roms/thrash.sfc" --warmup=0 --frames=3600)
	r=$(sfield "$D/$1-thrash.out" refused); h=$(sfield "$D/$1-thrash.out" hot)
	[ "${h:-0}" -ge 6 ] && [ "$h" -le 13 ] && [ "${r:-0}" -ge 3 ] || l="$l FAIL:bound"
	x=$(sed -n 's/^gsujit [a-z]* .* flushed=\([0-9]*\).*/\1/p' "$D/$1-thrash.out" | sort -n | tail -1); [ "${x:-99}" -le 24 ] || l="$l FAIL:flushes"
	# a game load or reset releases the bound: a reset every 40 frames, each time the area fills again and starts anew
	t=$(TIMEOUT=1800 row $1 thrashreset "$QEMU" -cpu 24Kc "$D/seq-$1" "$D/roms/thrash.sfc" +40 r +40 r +40 r +40)
	g=$(sfield "$D/$1-thrashreset.out" hot); [ "${g:-0}" -ge 4 ] || t="$t FAIL:reset"
	echo "$l hot=$h refused=$r flushmax=$x"; echo "$t hot=$g"
}
case $W in
gen)
	G=${GSUDIR:-$FROG2000/cores/snes9x2005/gen/gsu}; g=$D/gen; t=$TREES/${1:-snes9x2005}/source; rm -rf "$g"; mkdir -p "$g"
	python3 -B "$G/gen_gsu.py" --src "$DEPS/snes9x2005/source/fxinst.c" --out "$g" --compact --jit \
		--prof "$G/prof_sfx1.txt" "$G/prof_sfx2.txt" > "$g/log" 2>&1
	cmp "$g/gsu_core.S" "$t/gsu_core.S"; cmp "$g/gsu_jit_gen.h" "$t/gsu_jit_gen.h"
	echo "gsujit gen: gsu_core.S and gsu_jit_gen.h equal those of $t" ;;
pad)
	${X}nm "$1" | awk '$3 == "gsu_jit_words" { a = $1 } $3 == "frog_gjpad3" { b = $1 } END { print a, b }' | {
		read -r a b; echo $(( (8192 - (0x$b - 0x$a) % 8192) % 8192 )); } ;;
rows|icoh)
	[ "$W" = rows ] || icohbin
	roms; build gsujit-s "$STRESS"; build gsujit-p "$SHIP"
	[ "$W" = rows ] || LOGS=1
	T=$D/$W.txt
	{ rows gsujit-s "${1:-60}"; rows gsujit-p "${1:-60}"
	[ "$W" != rows ] || { build gsujit-b "$BOUND" && bound gsujit-b; }; } > "$T.tmp"
	if [ "$W" = icoh ]; then
		for f in "$D"/gsujit-?-*.icoh; do
			l=$(grep '^icoh ' "$f"); case "$l" in *" violations=0 "*"forbidden_flushed=0"*) s=ok ;; *) s=FAIL ;; esac
			echo "icoh $(basename "$f" .icoh) ${l#icoh } $s"
		done >> "$T.tmp"
	fi
	mv "$T.tmp" "$T"; cat "$T"
	! grep -q 'FAIL\|builds=0' "$T" ;;
fail)
	A=${1:-snes9x2005}; roms; bad=0; T=$D/fail.txt; : > "$T"
	${X}gcc $(core_flags O2) -std=gnu11 -Wall -Wextra -c "$HERE/test/gsujitfail.c" -o "$D/gsujitfail.o"
	EXTRA_LDFLAGS="-Wl,--wrap=syscall,--wrap=cacheflush $D/gsujitfail.o" PINS= ORDER_FILE= \
		"$FROG2000/bench/link-frogbench.sh" "$A" gsujitfail > "$D/fail.build.log" 2>&1 || { cat "$D/fail.build.log"; exit 2; }
	for k in fuzz-$S1 high edge; do
		for m in none mmap flush0 flush1 stale; do
			GSUJIT_FAIL=$m "$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-gsujitfail" "$D/roms/$k.sfc" --warmup=0 --frames=${FRAMES:-600} > "$D/fail.out" 2>/dev/null || echo "exit=$?" >> "$D/fail.out"
			h=$(grep '^hash=\|^exit=' "$D/fail.out"); [ $m != none ] || h0=$h
			c=$(sed -n 's/^core_stats //p' "$D/fail.out")
			case $m in
			none)   want='active=1 selftest=ok .* flush_failed=0 fallbacks=0 ' ;;
			mmap)   want='active=0 selftest=no-memory blocks=0 builds=0 .* fallbacks=1 ' ;;
			flush0) want='active=0 selftest=no-flush blocks=0 builds=0 .* fallbacks=1 ' ;;
			flush1) want='active=0 selftest=ok blocks=0 builds=0 .* aborted=1 flushes=1 flush_us=[0-9]*/[0-9]* flush_frame=1 flush_failed=1 fallbacks=1 ' ;;
			stale)  want='active=0 selftest=FAILED blocks=0 builds=0 .* fallbacks=1 ' ;;
			esac
			s=ok; [ -n "$h" ] && [ "$h" = "$h0" ] || s="FAIL:hash"
			echo "$c " | grep -q "^gsujit $want" || s="$s FAIL:core_stats"
			[ "$s" = ok ] || bad=1
			echo "$k $m $s | $c" | tee -a "$T"
		done
	done
	rm -f "$OUT"/bench/*/frogbench-gsujitfail
	exit $bad ;;
mut)
	icohbin; roms; bad=0; T=$D/mut.txt; : > "$T"; export DEPS
	# the translator as the patch series makes it: only files that 0026 and 0031 add or change there
	rm -rf "$D/tree"; mkdir -p "$D/tree/source"
	python3 -I - "$D/tree/source/frogos_gsujit.c" "$HERE"/patches/0026-*.patch <<'PY'
import re, sys
m = re.search(r'^\+\+\+ b/source/frogos_gsujit\.c.*\n@@ -0,0 \+1,\d+ @@.*\n((?:\+.*\n)+)', open(sys.argv[2]).read(), re.M)
open(sys.argv[1], 'w').write(''.join(l[1:] for l in m.group(1).splitlines(True)))
PY
	python3 -I -c 'import re, sys; s = open(sys.argv[1]).read(); print(re.search(r"^--- a/source/frogos_gsujit\.c\n(?:[-+ @\\].*\n)+", s, re.M).group(0), end="")' "$HERE"/patches/0031-*.patch | patch -s -d "$D/tree" -p1
	want=
	for m in $(python3 -B "$HERE/test/gsujitmut.py" "$HERE/patches/0026-gsu-jit.patch" "$D/tree/source/frogos_gsujit.c" "$D/mut" "$@"); do
		case $m in bound*) df=$BOUND ;; memo_*) df="-DGSU_ASM -DGSU_JIT" ;; *) df=$STRESS ;; esac
		if [ -z "$want" ] && [ "$df" = "-DGSU_ASM -DGSU_JIT" ]; then
			build gsujit-n "$df" && want=$("$QEMU" -cpu 24Kc "$D/seq-gsujit-n" "$D/roms/memo.sfc" $MEMOSEQ 2>/dev/null | grep '^seq ')
		fi
		build mut-$m "$df" "$D/mut/gsujit-$m.patch" || { bad=1; echo "$m BUILD FAILED" >> "$T"; continue; }
		case $m in noflush|nopatchflush|flushshort|flushdcache) ic=1 ;; *) ic=0 ;; esac
		if [ $ic = 1 ]; then
			row mut-$m edge "$QEMU" -cpu 24Kc -plugin "$ICOH" -d plugin -D "$D/mut-$m.icoh" "$OUT/bench/qemu/frogbench-snes9x2005-mut-$m" "$D/roms/fuzz-$S1.sfc" --warmup=0 --frames=20 > /dev/null
			l=$(grep '^icoh ' "$D/mut-$m.icoh")
			case "$l" in *" violations=0 "*) echo "$m SURVIVED ($l)"; bad=1 ;; *) echo "$m KILLED by icoh ($l)" ;; esac
		elif [ "${m#memo_}" != $m ]; then	# both sides of the check share the table: compare with the build without the mutation
			got=$("$QEMU" -cpu 24Kc "$D/seq-mut-$m" "$D/roms/memo.sfc" $MEMOSEQ 2>&1 | grep -a '^seq \|signal' || true)
			if [ -z "$got" ]; then echo "$m WRONG: the run gave no result"; bad=1	# no kill
			elif [ -n "$want" ] && [ "$got" != "$want" ]; then echo "$m KILLED by memo ($got, want $want)"; else echo "$m SURVIVED"; bad=1; fi
		elif [ "$df" = "$BOUND" ]; then
			l=$(bound mut-$m | tr '\n' ' '); case "$l" in *FAIL*) echo "$m KILLED by thrash ($l)" ;; *) echo "$m SURVIVED ($l)"; bad=1 ;; esac
		elif [ $m = selftest ]; then
			rows mut-$m 10 > "$D/mut-$m.rows"
			if grep -q FAIL "$D/mut-$m.rows" || grep -v ' builds=0 ' "$D/mut-$m.rows" | grep -q .; then echo "$m WRONG: not off, or a row fails"; bad=1
			else echo "$m OK: translator off, all rows pass"; fi
		else
			ROWS=$ROWK; case $m in span_*|fill*) ROWK="span fill" ;; pipe|incflag) ROWK="budget-2 wrap" ;; esac	# those two never end in edge
			FIRST=1 TIMEOUT=${TIMEOUT:-900} rows mut-$m 30 > "$D/mut-$m.rows"; ROWK=$ROWS
			# a row that ran out of time shows nothing about the mutant
			if grep -q "FAIL:exit=124" "$D/mut-$m.rows"; then echo "$m TIMEOUT, not judged"; bad=1
			elif grep -q FAIL "$D/mut-$m.rows"; then echo "$m KILLED by $(grep FAIL "$D/mut-$m.rows" | awk '{printf "%s ", $2}')"
			else echo "$m SURVIVED"; bad=1; fi
		fi >> "$T"
		tail -1 "$T"
		rm -f "$OUT/cores/snes9x2005-mut-$m".* "$OUT"/bench/*/frogbench-snes9x2005-mut-$m "$D/seq-mut-$m"*; rm -rf "$OUT/trees/snes9x2005-mut-$m"
	done
	exit $bad ;;
hash)
	A=$1; B=$2; N=${3:-300}; roms; bad=0; T=$D/hash.txt; : > "$T"
	[ -f "$OUT/lib/libfrog.a" ] || { echo "no $OUT/lib/libfrog.a (link a frogbench first)" >&2; exit 2; }
	for x in "$A" "$B"; do seqbin $x "$OUT/cores/$x.a"; done
	cmp2() {	# KEY A-OUTPUT B-OUTPUT
		if [ -n "$2" ] && [ "$2" = "$3" ]; then echo "$1 same $2"; else echo "$1 DIFF [$2] [$3]"; bad=1; fi >> "$T"
	}
	hb=; [ -z "${HEAP:-}" ] || hb=$(heapbin "$B")
	for f in "$D"/roms/*.sfc; do
		k=$(basename "$f" .sfc)
		for x in "$A" "$B"; do
			fb=$OUT/bench/qemu/frogbench-$(bname $x); [ -z "$hb" ] || [ $x = "$A" ] || fb=$hb
			h=$("$QEMU" -cpu 24Kc "$fb" "$f" --warmup=0 --frames=$N 2>/dev/null | grep '^hash=' || true)
			i=$("$QEMU" -cpu 24Kc "$D/seq-$x" "$f" 7:$N 2>/dev/null | grep '^seq ' || true)
			[ $x = "$A" ] && { ha=$h; ia=$i; }
		done
		cmp2 "$k" "$ha" "$h"; cmp2 "$k@7" "$ia" "$i"
	done
	for x in "$A" "$B"; do
		i=$("$QEMU" -cpu 24Kc "$D/seq-$x" "$D/roms/memo.sfc" $MEMOSEQ 2>/dev/null | grep '^seq ' || true)
		[ $x = "$A" ] && ia=$i
	done
	cmp2 "memo@spoilt" "$ia" "$i"
	[ -z "${STATES:-}" ] || while IFS='|' read -r rom st; do
		for x in "$A" "$B"; do
			i=$("$QEMU" -cpu 24Kc "$D/seq-$x" "$rom" "=$st" 7:$N 2>/dev/null </dev/null | grep '^seq ' || true)
			[ $x = "$A" ] && ia=$i
		done
		cmp2 "state$(basename "$st" | tr ' ' _)@7" "$ia" "$i"
	done < "$STATES"
	cat "$T"; echo "gsujit hash: $(grep -c ' same ' "$T") same, $(grep -c DIFF "$T" || true) different"
	exit $bad ;;
strict)
	A=${1:-snes9x2005}; N=${2:-120}; B=$OUT/bench/qemu/frogbench-$(bname $A); icohbin; roms; [ -z "${HEAP:-}" ] || B=$(heapbin "$A"); bad=0; nb=0; T=$D/strict.txt; : > "$T"
	one() {	# KEY ROM OPTIONS
		k=$1; rom=$2; opt=$3; rm -f "$D/dump.bin"
		eval "ICOH_DUMP=\"$D/dump.bin\" \"$QEMU\" -cpu 24Kc -plugin \"$ICOH,max=4000\" -d plugin -D \"$D/strict.log\" \"$B\" \"\$rom\" $opt" > "$D/strict.out" 2>&1 < /dev/null || { echo "$k FAIL:run" >> "$T"; bad=1; return 0; }
		l=$(grep '^icoh ' "$D/strict.log"); s=ok
		c=$(python3 -B -I "$HERE/test/gsujitdump.py" "$D/dump.bin") || s=FAIL:dump
		case "$l" in *" violations=0 "*) ;; *) s="$s FAIL:icoh" ;; esac
		case "$c" in *"'builds': "*) ;; *) s="$s nobuild" ;; esac
		case "$s" in *FAIL*) bad=1 ;; ok) nb=$((nb + 1)) ;; esac
		echo "$k $s ${l#icoh } | $(echo "$c" | sed 's/.*dump.bin //' | tr '\n' ' ')" >> "$T"
	}
	python3 -B "$HERE/test/gsujitrom.py" cheat "$D/roms/cheat.sfc" > /dev/null
	for f in "$D"/roms/*.sfc; do one "$(basename "$f" .sfc)" "$f" "--warmup=0 --frames=$N"; done
	[ -z "${STATES:-}" ] || while IFS='|' read -r k rom opt; do one "$k" "$rom" "$opt"; done < "$STATES"
	[ $nb -ge 15 ] || { echo "only $nb runs built code: FAIL" >> "$T"; bad=1; }
	rm -f "$D/dump.bin"; cat "$T"; echo "gsujit strict: $(grep -c ' ok ' "$T") ok, $(grep -c FAIL "$T" || true) failed"; exit $bad ;;
mmap)
	B=$OUT/bench/qemu/frogbench-$(bname ${1:-snes9x2005}); roms; sh "$HERE/test/genroms.sh" >/dev/null; bad=0
	o=$(awk '$1 == "gen/vramdma-v0" || $1 ~ /vramdma/ { print $2; exit }' "$OUT/snes/genroms.list")
	for x in "$D/roms/edge.sfc 1" "$o 0"; do
		"$QEMU" -cpu 24Kc -strace "$B" "${x% *}" --warmup=0 --frames=30 > /dev/null 2> "$D/strace.log" || { echo "mmap: ${x% *} does not run"; exit 2; }
		grep -a 'mmap.*PROT_EXEC' "$D/strace.log" > "$D/strace.x" || true
		n=$(wc -l < "$D/strace.x"); g=$(grep -a -c 'mmap2\{0,1\}(NULL,108560,PROT_EXEC|PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0)' "$D/strace.x" || true)
		s=ok; [ "$n" = "${x#* }" ] && [ "$g" = "$n" ] || { s=FAIL; bad=1; cat "$D/strace.x"; }
		echo "gsujit mmap $(basename "${x% *}"): $n executable mappings, $g as wanted: $s"
	done
	exit $bad ;;
tabs)
	bad=0
	for f in "$@"; do python3 -I - "$f" "$X" <<'PY' || bad=1
import subprocess, struct, sys
f, X = sys.argv[1:3]; run = lambda *a: subprocess.run([X + a[0], *a[1:], f], capture_output=True, text=True).stdout
S = sorted({int(p[0], 16): p[2] for p in (l.split() for l in run('nm').split('\n')) if len(p) == 3}.items())
i = [q[1] for q in S].index('gsu_jit_tabs'); a = S[i][0]; n = S[i + 1][0] - a
d = open(f, 'rb').read(); w = None
for l in run('readelf', '-SW').split('\n'):
    p = l.replace('[ ', '[').split()
    if len(p) > 6 and p[0][0] == '[' and p[0][1:2].isdigit() and p[1] != 'NULL' and p[1] != '':
        try: sa, so, sz = (int(x, 16) for x in p[3:6])
        except ValueError: continue
        if sa and sa <= a and a + n <= sa + sz: w = struct.unpack('<%dI' % (n // 4), d[so + a - sa:so + a - sa + n])
lo = (a + 4095) & ~4095; e = []
rel = [int(l.split()[0], 16) for l in run('readelf', '-rW').split('\n') if len(l.split()) > 2 and l.split()[2].startswith('R_MIPS')]
if w is None: e.append('table bytes not found')
elif lo + 4096 > a + n: e.append('window outside the tables')
else:
    if any(0x80000000 <= x < 0xa0000000 for x in w): e.append('a word looks like an address')
    if max(w[(lo - a) // 4:(lo - a) // 4 + 1024]) > 0xffff: e.append('a word of the window is above 64 KiB')
if any(a <= r < a + n for r in rel): e.append('relocations in the tables')
print('gsujit tabs %s: window %#x-%#x in %#x+%d, %s' % (f.split('/')[-1], lo, lo + 4095, a, n, 'FAIL ' + '; '.join(e) if e else 'ok')); sys.exit(bool(e))
PY
	done; exit $bad ;;
*) echo "usage: gsujit.sh rows|icoh|strict|tabs|mmap|fail|mut|hash|gen|pad" >&2; exit 2 ;;
esac
