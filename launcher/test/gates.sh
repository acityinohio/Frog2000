#!/bin/sh
# SPDX-License-Identifier: MIT
#
# launcher/test/gates.sh [GATE...]
#
# The launcher's verification gates.  Default: all, in this order.
#   clean     build.sh into an empty OUT ($OUT/launcher/gates/clean-out):
#             libfrog + device static PIE (audit.sh inside build.sh) + host +
#             mipshost, no compiler warnings; then the normal build into
#             $OUT, twice (idempotent), and the stripped device binary of
#             the clean build must equal the normal one byte for byte
#   audit     audit.sh on $OUT/launcher/frog2000-launcher; ELF checks (static
#             PIE: ET_DYN, no PT_INTERP, no NEEDED, MIPS32r1 little endian)
#   isa       no seb/seh/wsbh/rotr/rotrv/rdhwr in the device binary
#   cloexec   every fd-creating call in the device sources passes O_CLOEXEC
#             (opendir: uClibc-ng opens with O_CLOEXEC, see lib gates);
#             no fopen anywhere (this uClibc-ng ignores "e")
#   host      test/run.py --mode host (x86-64 FROG_HOST launcher, all tests,
#             required screenshots into $OUT/launcher/shots, emptied first)
#   mips      test/run.py --mode mips (MIPS FROG_HOST build, qemu-mipsel 24Kc)
#   shots     test/shots.py: every required screenshot present (+ sheet)
#   mutations test/mutations.py: every mutation caught by its owning test
#   qemu      (not in the default list) test/qemu_launcher.py: the device
#             binary in the Frog2000 image under the QEMU sf2000 board; needs
#             $OUT/os/bisrv.asd and no other qemu-system-mipsel running
#             (one QEMU system instance at a time); exit 77 = SKIP
# Evidence: $OUT/launcher/gates/<gate>.log; verdicts:
# $OUT/launcher/gates/summary.txt.  Exit 0 only when every gate passed.
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/.." && pwd)
FROG2000=$(cd "$SRC/.." && pwd)
REPO=$FROG2000
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
export OUT JOBS="${JOBS:-2}"
G=$OUT/launcher/gates
mkdir -p "$G"
SUM=$G/summary.txt
GATES=${*:-clean audit isa cloexec host mips shots mutations}
: > "$SUM.tmp"
rc=0

verdict() { # gate status detail
	printf '%-10s %-4s %s\n' "$1" "$2" "$3" | tee -a "$SUM.tmp"
	[ "$2" = PASS ] || rc=1
}

g_clean() {
	C=$G/clean-out
	rm -rf "$C"
	mkdir -p "$C"
	if ! OUT=$C FROG2000_OUT=$C "$SRC/build.sh" > "$G/clean.build1.log" 2>&1; then
		verdict clean FAIL "build into an empty OUT failed (clean.build1.log)"
		return
	fi
	for f in frog2000-launcher frog2000-launcher.debug host/frog2000-launcher host/standin mipshost/frog2000-launcher; do
		[ -s "$C/launcher/$f" ] || { verdict clean FAIL "missing $f"; return; }
	done
	grep -q '^ok .*frog2000-launcher (rdhwr sites: 0)' "$G/clean.build1.log" ||
		{ verdict clean FAIL "audit.sh did not pass in the clean build"; return; }
	"$SRC/build.sh" > "$G/clean.build2.log" 2>&1 && "$SRC/build.sh" > "$G/clean.build3.log" 2>&1 ||
		{ verdict clean FAIL "build into $OUT failed (clean.build2/3.log)"; return; }
	a=$(sha256sum < "$C/launcher/frog2000-launcher" | cut -c1-16)
	b=$(sha256sum < "$OUT/launcher/frog2000-launcher" | cut -c1-16)
	ls -l "$C/launcher/frog2000-launcher" "$C/launcher/host/frog2000-launcher" \
		"$C/launcher/mipshost/frog2000-launcher" > "$G/clean.log"
	echo "device sha256 clean=$a normal=$b" >> "$G/clean.log"
	rm -rf "$C"
	[ "$a" = "$b" ] || { verdict clean FAIL "device binary differs between the clean and the normal build"; return; }
	verdict clean PASS "empty-OUT build ok (lib + device + host + mipshost, warnings are errors); rebuilt twice; device sha256 $a reproducible"
}

g_audit() {
	B=$OUT/launcher/frog2000-launcher
	{
		"$FROG2000/tools/audit.sh" "$B" "$OUT/launcher/frog2000-launcher.debug"
		echo "rc=$?"
		"${X}readelf" -h -l -d "$B"
	} > "$G/audit.log" 2>&1
	grep -q '^rc=0$' "$G/audit.log" || { verdict audit FAIL "audit.sh failed"; return; }
	grep -q 'Type:.*DYN' "$G/audit.log" || { verdict audit FAIL "not ET_DYN (PIE)"; return; }
	if grep -q 'INTERP\|NEEDED' "$G/audit.log"; then verdict audit FAIL "has PT_INTERP or NEEDED"; return; fi
	grep -q 'Flags:.*mips32' "$G/audit.log" || { verdict audit FAIL "not MIPS32"; return; }
	grep -q "little endian" "$G/audit.log" || { verdict audit FAIL "not little endian"; return; }
	verdict audit PASS "audit.sh ok; static PIE (ET_DYN, no INTERP/NEEDED), mips32 LE, $(wc -c < "$B") bytes"
}

g_isa() {
	"${X}objdump" -d "$OUT/launcher/frog2000-launcher.debug" > "$G/isa.dis" 2>&1
	n=$(grep -cE '^ +[0-9a-f]+:	[0-9a-f]{8} 	' "$G/isa.dis")
	bad=$(grep -E '	(seb|seh|wsbh|rotr|rotrv|rdhwr)( |	|$)' "$G/isa.dis" | tee "$G/isa.log" | wc -l)
	rm -f "$G/isa.dis"
	[ "$bad" = 0 ] && [ "$n" -gt 1000 ] && verdict isa PASS "$n instructions, 0 seb/seh/wsbh/rotr/rotrv/rdhwr" ||
		verdict isa FAIL "$bad forbidden of $n (isa.log)"
}

g_cloexec() {
	DEVSRC="main.c games.c art.c ui.c icons.c uidat.c ident.c"
	(
		cd "$SRC" || exit 1
		echo "fd-creating calls in the device sources:"
		grep -nE '\b(open|openat|creat|socket|pipe|pipe2|dup|dup2|dup3|fopen|fdopen|opendir|accept|memfd_create|eventfd|timerfd_create|signalfd|inotify_init)[[:space:]]*\(' $DEVSRC
		echo "fopen anywhere in the launcher and its tests:"
		grep -nE '\bfopen[[:space:]]*\(' ./*.c test/*.c
		echo "open() in hostio.c / standin.c without O_CLOEXEC:"
		grep -nE '\bopen[[:space:]]*\(' hostio.c test/standin.c | grep -v O_CLOEXEC
	) > "$G/cloexec.log" 2>&1
	bad=$(sed -n '/^fd-creating/,/^fopen anywhere/p' "$G/cloexec.log" | grep -E '^[a-z]+\.c:' |
		grep -vE 'opendir\(' | grep -vc O_CLOEXEC)
	fo=$(sed -n '/^fopen anywhere/,/^open() in/p' "$G/cloexec.log" | grep -cE '\.c:')
	ho=$(sed -n '/^open() in/,$p' "$G/cloexec.log" | grep -cE '\.c:')
	nod=$(grep -cE '^[a-z]+\.c:.*opendir\(' "$G/cloexec.log")
	imp=$("${X}nm" -u "$OUT/launcher/frog2000-launcher.debug" 2>/dev/null | wc -l)
	echo "undefined symbols in the static device binary: $imp" >> "$G/cloexec.log"
	if [ "$bad" = 0 ] && [ "$fo" = 0 ] && [ "$ho" = 0 ]; then
		verdict cloexec PASS "device sources: only opendir ($nod sites, uClibc O_CLOEXEC); no fopen; host/stand-in opens all O_CLOEXEC; runtime: every player inherits fds 0,1,2 only (host/mips tests)"
	else
		verdict cloexec FAIL "$bad device fd calls without O_CLOEXEC, $fo fopen, $ho host opens (cloexec.log)"
	fi
}

g_tests() { # mode
	if [ "$1" = host ]; then
		rm -rf "$OUT/launcher/shots"
	fi
	python3 "$HERE/run.py" --mode "$1" > "$G/$1.log" 2>&1
	r=$?
	line=$(grep '^run.py:' "$G/$1.log" | tail -n 1)
	note=$(grep '^note:' "$G/$1.log" | tail -n 1)
	[ $r = 0 ] && verdict "$1" PASS "$line; $note" || verdict "$1" FAIL "${line:-run.py crashed} ($1.log)"
}

g_shots() {
	python3 "$HERE/shots.py" > "$G/shots.log" 2>&1 &&
		verdict shots PASS "$(tail -n 1 "$G/shots.log")" ||
		verdict shots FAIL "$(grep -c MISSING "$G/shots.log") missing (shots.log)"
}

g_mutations() {
	python3 "$HERE/mutations.py" > "$G/mutations.log" 2>&1 &&
		verdict mutations PASS "$(tail -n 1 "$G/mutations.log")" ||
		verdict mutations FAIL "$(tail -n 1 "$G/mutations.log") (mutations.log)"
}

g_qemu() {
	if pgrep -f qemu-system-mipsel > /dev/null; then
		verdict qemu SKIP "another qemu-system-mipsel is running (one at a time)"
		return
	fi
	python3 "$HERE/qemu_launcher.py" > "$G/qemu.log" 2>&1
	r=$?
	line=$(grep '^qemu_launcher:' "$G/qemu.log" | tail -n 1)
	case $r in
	0) verdict qemu PASS "$line" ;;
	77) verdict qemu SKIP "$line" ;;
	*) verdict qemu FAIL "${line:-qemu_launcher.py crashed} (qemu.log)" ;;
	esac
}

for g in $GATES; do
	case $g in
	clean) g_clean ;;
	audit) g_audit ;;
	isa) g_isa ;;
	cloexec) g_cloexec ;;
	host | mips) g_tests "$g" ;;
	shots) g_shots ;;
	mutations) g_mutations ;;
	qemu) g_qemu ;;
	*) verdict "$g" FAIL "unknown gate" ;;
	esac
done
mv -f "$SUM.tmp" "$SUM"
echo "gates.sh: $([ $rc = 0 ] && echo PASS || echo FAIL) (summary $SUM)"
exit $rc
