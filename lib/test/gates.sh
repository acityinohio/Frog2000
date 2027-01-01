#!/bin/sh
# SPDX-License-Identifier: MIT
#
# lib/test/gates.sh [GATE...]: the libfrog acceptance gates.
#   build      build.sh: the release archives in $OUT/lib (used by the
#              isa/cloexec/writer/smoke gates)
#   unit       run.sh: every unit test natively and under qemu-mipsel
#   clean      the three archives (and libhcge.a) from an empty OUT, no
#              warnings, a second run rebuilds byte-identical archives
#   isa        no seb/seh/wsbh/rotr/rotrv/rdhwr in the MIPS archives
#   cloexec    every fd-creating call site has O_CLOEXEC (source scan),
#              runtime open() audit, uClibc opendir flags, libc imports
#   pad        lifted keypad code identical to sf2000-pad.c, constants,
#              debounce statement sequence
#   keymap     raw bit order = QEMU SF2000_KEY_* = sf2000-pad buttons[],
#              logical bits = FROG_BTN_*
#   writer     frog_ab async writer: no calls/relocations, inline syscalls
#              only, close_range first; trampoline; clone flags without
#              CLONE_FILES; no other process creation in the archive
#   smoke      device smoke binary: static PIE through audit.sh, and a
#              -static -no-pie copy run under qemu-mipsel
#   mutations  mutations.sh: 24/24 caught
# Default: all, in that order.  Evidence: $OUT/lib/gates/<gate>.log,
# verdicts: $OUT/lib/gates/summary.txt.  Exit 0 only if every gate passes.
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
LGCC=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
WORK=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
QEMU=${QEMU_MIPSEL:-$WORK/qemu-user/inst/bin/qemu-mipsel}
AUDIT=${FROG_AUDIT:-$LIB/../tools/audit.sh}
GE_DIR=${FROG2000_GE_DIR:-$WORK/frog2k-linux/ge}
REF_PAD=$WORK/frog2k-linux/userspace/sf2000-pad.c
QEMU_SF2000=$WORK/frog2k-qemu/qemu/hw/mips/sf2000.c
PY="python3 -I $HERE/gatecheck.py"
export OUT TC FROG2000_WORK="$WORK"

G=$OUT/lib/gates
mkdir -p "$G"
cd "$G" || exit 1

fail() { echo "FAIL: $*"; return 1; }

# ---------------------------------------------------------------- build
g_build() {
	"$LIB/build.sh"
}

# ---------------------------------------------------------------- unit
g_unit() {
	"$HERE/run.sh" || return 1
	nt=$(grep -c "^T(t_" "$HERE/tests.def")
	for l in "$OUT/lib/test/host/run.log" "$OUT/lib/test/mips/run.log"; do
		echo "== $l"
		grep -E "^(checks=|FAIL|     async writer)" "$l"
		grep -q "^checks=[0-9]* failures=0 tests=$nt opens_audited=[1-9][0-9]* cloexec_violations=0$" "$l" ||
			fail "$l summary"  || return 1
	done
}

# ---------------------------------------------------------------- clean
g_clean() {
	co=$G/clean-out
	rm -rf "$co"
	mkdir -p "$co"
	echo "== build 1 from an empty OUT=$co"
	OUT=$co "$LIB/build.sh" || return 1
	arch="$co/lib/libfrog.a $co/lib/host/libfrog.a $co/lib/mipshost/libfrog.a $co/lib/libhcge.a"
	for a in $arch; do
		[ -s "$a" ] || fail "missing $a" || return 1
	done
	echo "== compiler flags (from build.sh)"
	grep -E '^(DEV_FLAGS|HOST_FLAGS|WARN)=' "$LIB/build.sh" | sed 's/\\$//'
	echo "== warning logs (must be empty)"
	for l in "$co/lib/dev/build.log" "$co/lib/host/build.log" "$co/lib/mipshost/build.log" \
		"$co/lib/ge-build.log"; do
		printf '%s: %s bytes\n' "$l" "$(wc -c < "$l")"
		[ ! -s "$l" ] || { cat "$l"; fail "warnings in $l"; return 1; }
	done
	echo "== archive formats"
	for a in $arch; do
		case $a in */host/*) od=objdump ;; *) od=${X}objdump ;; esac
		printf '%-60s %s, %s members\n' "$a" \
			"$($od -f "$a" | sed -n 's/.*file format //p' | sort -u | tr '\n' ' ')" \
			"$(ar t "$a" | wc -l)"
	done
	${X}objdump -f "$co/lib/libfrog.a" | grep -q "file format elf32-tradlittlemips" || return 1
	objdump -f "$co/lib/host/libfrog.a" | grep -q "file format elf64-x86-64" || return 1
	${X}objdump -f "$co/lib/mipshost/libfrog.a" | grep -q "file format elf32-tradlittlemips" || return 1
	sha256sum $arch > "$G/clean-1.sha256"
	echo "== build 2 (idempotence) in the same OUT"
	OUT=$co "$LIB/build.sh" || return 1
	sha256sum $arch > "$G/clean-2.sha256"
	cat "$G/clean-2.sha256"
	cmp "$G/clean-1.sha256" "$G/clean-2.sha256" || fail "archives changed on rebuild" || return 1
	echo "rebuild: byte-identical archives"
}

# ---------------------------------------------------------------- isa
g_isa() {
	rc=0
	for a in "$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" "$OUT/lib/mipshost/libfrog.a"; do
		${X}objdump -d "$a" | awk -F'\t' 'NF >= 3 && $1 ~ /^ *[0-9a-f]+:$/ { split($3, m, " "); print m[1] }' \
			> "$G/isa.mn" || return 1
		n=$(wc -l < "$G/isa.mn")
		forbidden=$(grep -cxE 'seb|seh|wsbh|rotr|rotrv|rdhwr' "$G/isa.mn")
		extins=$(grep -cxE 'ext|ins' "$G/isa.mn")
		echo "$a: $n instructions; seb/seh/wsbh/rotr/rotrv/rdhwr: $forbidden; ext/ins (implemented on HC15xx): $extins"
		[ "$n" -gt 1000 ] || rc=1
		[ "$forbidden" = 0 ] || rc=1
	done
	rm -f "$G/isa.mn"
	return $rc
}

# ---------------------------------------------------------------- cloexec
g_cloexec() {
	rc=0
	echo "== source scan (libfrog, tests, GE sources linked into libhcge.a)"
	$PY cloexec "$LIB"/src/*.c "$LIB"/src/*.h "$LIB"/test/*.c "$LIB"/test/*.h \
		"$GE_DIR/hcge_linux.c" "$GE_DIR/hcge_node.c" || rc=1
	echo "== runtime audit (every open/open64/openat in the unit tests is wrapped)"
	for l in "$OUT/lib/test/host/run.log" "$OUT/lib/test/mips/run.log"; do
		s=$(grep "^checks=" "$l")
		echo "$l: $s"
		case $s in *" cloexec_violations=0") ;; *) rc=1 ;; esac
	done
	echo "== uClibc opendir(): flags passed to __open2_nocancel"
	t=$G/cloexec.tmp
	rm -rf "$t"
	mkdir -p "$t"
	(cd "$t" && ${X}ar x "$S/libc.a" opendir.os) || rc=1
	# the call window: GOT load of __open2_nocancel .. jalr + delay slot
	${X}objdump -dr "$t/opendir.os" | grep -B7 -A1 "R_MIPS_JALR.*__open2_nocancel" > "$t/win"
	cat "$t/win"
	if [ "$(grep -c "R_MIPS_JALR.*__open2_nocancel" "$t/win")" = 1 ] &&
		grep -q "lui	a1,0x9$" "$t/win" && grep -q "addiu	a1,a1,128$" "$t/win" &&
		[ "$(grep -cE "	(lui|addiu|li|move|or|ori)	a1," "$t/win")" = 2 ]; then
		echo "a1 = 0x90080 = O_CLOEXEC(0x80000) | O_DIRECTORY(0x10000) | O_NONBLOCK(0x80): close-on-exec"
	else
		rc=1
	fi
	grep -n "FOPEN_CLOSEEXEC" "$TC/mipsel-unknown-linux-uclibc/sysroot/usr/include/bits/uClibc_config.h"
	echo "(stdio fopen cannot set O_CLOEXEC on the device, so libfrog never uses it)"
	rm -rf "$t"
	echo "== libc imports of the device archive that create file descriptors"
	${X}nm -u "$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" 2>/dev/null | awk '{print $NF}' | sort -u > "$G/imports.txt"
	fdc=$(grep -xE 'open|open64|openat|openat64|creat|creat64|fopen|fopen64|freopen|fdopen|pipe|pipe2|socket|socketpair|accept|accept4|dup|dup2|dup3|opendir|fdopendir|eventfd|memfd_create|inotify_init|inotify_init1|epoll_create|epoll_create1|timerfd_create|signalfd|mkstemp|mkostemp|tmpfile|fcntl|fcntl64|popen|system' "$G/imports.txt" | tr '\n' ' ')
	echo "fd creators imported: $fdc"
	for f in $fdc; do
		case $f in open64|opendir|open) ;; *) echo "unexpected fd creator: $f"; rc=1 ;; esac
	done
	return $rc
}

# ---------------------------------------------------------------- pad
g_pad() {
	[ -f "$REF_PAD" ] || fail "no $REF_PAD" || return 1
	$PY paddiff "$REF_PAD" "$LIB/src/frog_pad.c"
}

# ---------------------------------------------------------------- keymap
g_keymap() {
	[ -f "$QEMU_SF2000" ] || fail "no $QEMU_SF2000" || return 1
	$PY keymap "$QEMU_SF2000" "$REF_PAD" "$LIB/src/frog_pad.c" "$LIB/include/frog_pad.h" \
		"$HERE/t_pad.c" || return 1
	echo "runtime: t_pad_mapping (raw bit i -> qemu_order[i], logical round trip) in run.sh:"
	grep -h "t_pad_mapping" "$OUT/lib/test/host/run.log" "$OUT/lib/test/mips/run.log"
	[ "$(grep -h "^ok   t_pad_mapping$" "$OUT/lib/test/host/run.log" "$OUT/lib/test/mips/run.log" | wc -l)" = 2 ]
}

# ---------------------------------------------------------------- writer
g_writer() {
	rc=0
	$PY writer mips-device "${X}objdump" "$OUT/lib/dev/obj/frog_ab.o" 274 || rc=1
	$PY writer mips-mipshost "${X}objdump" "$OUT/lib/mipshost/obj/frog_ab.o" 274,18 || rc=1
	$PY writer x86-64-host objdump "$OUT/lib/host/obj/frog_ab.o" 0x111,0x11 || rc=1
	echo "== process creation anywhere in the device archive"
	pc=$(${X}nm -u "$OUT/lib/libfrog.a" | awk '{print $NF}' |
		grep -xE 'fork|vfork|clone|__clone|clone3|posix_spawn|posix_spawnp|pthread_create|system|popen|daemon' | tr '\n' ' ')
	echo "libc process creators imported: '${pc}'"
	[ -z "$pc" ] || rc=1
	refs=$(${X}objdump -dr "$OUT/lib/libfrog.a" | grep -cE "R_MIPS_JALR[[:space:]]+frog_ab_clone_raw")
	echo "calls of frog_ab_clone_raw in the device archive: $refs"
	[ "$refs" = 1 ] || rc=1
	echo "== source: the only clone flags"
	grep -n "= frog_ab_clone_raw(" "$LIB/src/frog_ab.c"
	echo "== runtime (t_ab_async: parent fds and pipe intact after the child's close_range)"
	grep -h "async writer\|t_ab_async" "$OUT/lib/test/host/run.log" "$OUT/lib/test/mips/run.log"
	[ "$(grep -h "^ok   t_ab_async$" "$OUT/lib/test/host/run.log" "$OUT/lib/test/mips/run.log" | wc -l)" = 2 ] || rc=1
	return $rc
}

# ---------------------------------------------------------------- smoke
g_smoke() {
	d=$G/smoke
	rm -rf "$d"
	mkdir -p "$d/run"
	dev=$(cat "$OUT/lib/frog.cflags") || return 1
	# shellcheck disable=SC2086
	${X}gcc $dev -std=c11 -Wall -Wextra -I"$LIB/third_party/stb" -c "$HERE/smoke.c" \
		-o "$d/smoke.o" 2> "$d/cc.log" || { cat "$d/cc.log"; return 1; }
	[ ! -s "$d/cc.log" ] || { cat "$d/cc.log"; fail "smoke.c warnings"; return 1; }
	${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
		-c "$WORK/frog2k-linux-frontend/src/nommu_new.cpp" -o "$d/nommu_new.o" || return 1
	echo "== static PIE, device link recipe (bench/link-frogbench.sh)"
	${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
		"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$d/smoke.o" "$d/nommu_new.o" \
		"$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" -lm \
		-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
		"$LGCC/crtendS.o" "$S/crtn.o" -o "$d/frog-smoke" || return 1
	"$AUDIT" "$d/frog-smoke" || fail "audit.sh" || return 1
	echo "device code linked into the audited binary:"
	${X}nm "$d/frog-smoke" | grep -E " (frog_pad_scan|frog_batt_tick|frog_backlight|frog_fb_present|frog_fb_present_rows|frog_ab_writer|frog_ab_clone_raw|hcge_open_context|hcge_blit|__wrap_malloc)$" |
		tee "$d/syms.txt"
	[ "$(wc -l < "$d/syms.txt")" = 10 ] || fail "device paths missing from the smoke binary" || return 1
	echo "== -static -no-pie copy under qemu-mipsel (static PIE does not start under qemu-user)"
	${X}gcc $dev -static -no-pie -Wl,--gc-sections "$d/smoke.o" "$OUT/lib/libfrog.a" \
		"$OUT/lib/libhcge.a" -lm -o "$d/frog-smoke-qemu" 2> "$d/ld.log" || { cat "$d/ld.log"; return 1; }
	"$QEMU" -cpu 24Kc "$d/frog-smoke-qemu" "$d/run" | tee "$d/run.log"
	grep -q "^smoke: ok$" "$d/run.log"
}

# ---------------------------------------------------------------- mutations
g_mutations() {
	"$HERE/mutations.sh" || return 1
	grep -q "^mutations: 24/24 caught$" "$OUT/lib/mut/summary.txt"
}

ALL="build unit clean isa cloexec pad keymap writer smoke mutations"
GATES=${*:-$ALL}
: > "$G/summary.txt.tmp"
rc=0
for g in $GATES; do
	case " $ALL " in *" $g "*) ;; *) echo "unknown gate $g" >&2; exit 2 ;; esac
	printf '== gate %s ... ' "$g"
	if "g_$g" > "$G/$g.log" 2>&1; then v=PASS; else v=FAIL; rc=1; fi
	echo "$v ($G/$g.log)"
	echo "$v $g" >> "$G/summary.txt.tmp"
done
mv -f "$G/summary.txt.tmp" "$G/summary.txt"
cat "$G/summary.txt"
exit $rc
