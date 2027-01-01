#!/bin/sh
# SPDX-License-Identifier: MIT
#
# bench/test/gates.sh [GATE...]: the bench lane's gates (all of
# them when none is named), each with a log and its evidence in $OUT/bench/gates/.
# Each gate's latest verdict is $OUT/bench/gates/<gate>.verdict, "GATE
# PASS|FAIL detail [date]"; summary.txt lists them all, so a gate that was
# not run this time shows the date of its last run.  Exit 0 when every gate
# that was run passes.
#
#   build      bench/build.sh from a clean OUT ($OUT/bench/gates/clean-out,
#              seeded only with the core archives, their .info files,
#              their I-cache order files and lrc.a).  It is run twice and the
#              second run must give byte-identical outputs.  Every output
#              must be present, audit.sh must pass on every device binary,
#              every Frog2000 device binary must meet its layout pins, if it
#              has any (layout/<core>-frog2000.pins, pinlayout.py check; our
#              own two cores have none), and the
#              baselines must be identical to $BASELINE_DIR.  A third run has one
#              baseline missing from BASELINE_DIR (the rebuild path).
#   static     run.py static: homebrew.fbench's 42 jobs, every headless binary one
#              the card carries.
#   qemu       run.py with every test, against $OUT/bench (bench/build.sh is
#              run on $OUT first, and before it the simple versions of our
#              two cores are built, snes-ref1 and genesis-ref1, which judge
#              the fast ones).
#              Evidence: GET_VARIABLE replies, the
#              player argv, the results numbering, the summary table, the
#              BIOS dir after --save=, the G8 checks (g8: the GBA Frog2000
#              build has G8 and its hashes == the non-G8 build's; card:
#              mksd.sh carries no G8 comparison build and fails on a job
#              file that runs the old one).  Needs $OUT/bench/qemu/
#              frogbench-gpsp_multicore-nog8, which bench/build.sh does not
#              build (cores/gpsp_multicore/build.sh G8=0 does).  Also: stop (B: real counts
#              "Stopped: R of N run", not-run rows, the last jobs that ran
#              on the final screen), caption (before a player job, left on
#              the panel, outside the timed window) and durable (strace:
#              each job's "# result" line fsynced before its end mark).
#   mutations  mutations.sh: every mutation is caught (frogbench-run.c,
#              frogbench.c and job-file mutations).
#   qemusys    qemu_bench.py: the Frog2000 image under the QEMU sf2000 board
#              (the real kernel, launcher, frogbench-run, Frog2000 frogbench
#              and the real player in bench mode); the results file must
#              pass check_results.py (summary ok=N failed=0, hash and
#              frame_us per job, player hash == headless hash), then box
#              art at the NOMMU decode budget after those games.  SKIP
#              (not FAIL) when the boot image, the launcher or
#              frog2000-gambatte has not been built.
#   perfctr    perfctr_sim.sh: the device-only perfctr.c against a simulated
#              CP0 under qemu-user: off by default (no CP0 access), on with
#              FROGBENCH_PERF=1 or --cfgmirror, and whichever kind of CP0
#              access the CPU refuses is met first under the trap
#              guard.
#   powercut   qemu_powercut.py: the same board; a reference run, then
#              power cuts (QMP quit, no settle) during the caption, headless
#              and player jobs, right after a job's end and in the summary:
#              every job that ended before the cut is complete on the card
#              (its hash = the reference's), the earlier results file is
#              byte-identical, fsck.vfat -n clean but for the dirty bit.
#              SKIP like qemusys.
#
# Resources: one qemu-user process at a time, make -j2 (lib/build.sh
# JOBS=2).  The clean OUT's binaries are deleted when the build gate passes.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
BENCH=$(cd "$HERE/.." && pwd)
FROG2000=$(cd "$BENCH/.." && pwd)
REPO=$FROG2000
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
FROG2000_OUT=$OUT
export OUT FROG2000_OUT
BASELINE_DIR=${BASELINE_DIR:-$FROG2000/build/baseline}
CORES="gambatte quicknes genesis snes gpsp_multicore pce_fast"
BASELINES="frogbench-snes9x2005-pic-O2 frogbench-gpsp-multicore-shipped frogbench-picodrive-pic-O3 \
frogbench-quicknes-pic-O2 frogbench-gambatte-pic-O2"
QEMU=${FROG2000_QEMU_USER:-$FROG2000/build/in/qemu-user/inst/bin/qemu-mipsel}
WD=${BENCH_TEST_DIR:-$OUT/bench/test}
G=$OUT/bench/gates
EV=$G/evidence
mkdir -p "$G" "$EV"

want=" $* "
wanted() { [ "$want" = "  " ] || case $want in *" $1 "*) return 0 ;; *) return 1 ;; esac; }
verdict() { # GATE PASS|FAIL DETAIL
	echo "$1 $2 $3 [$(date -u '+%Y-%m-%d %H:%M UTC')]" | tee "$G/$1.verdict"
}
summary() {
	for g in main-build build static qemu mutations perfctr qemusys powercut; do
		if [ -f "$G/$g.verdict" ]; then cat "$G/$g.verdict"; fi
	done > "$G/summary.txt"	# a gate never run in this OUT: no line (not a set -e exit)
}
lock_for() {
	case $1 in
	picodrive|quicknes|pce_fast) echo "$OUT/cores/.lrc-link.lock" ;;
	*) echo "$OUT/cores/.$1-link.lock" ;;
	esac
}
shalist() { # DIR...: "sha256  relative path" of every regular file
	for d in "$@"; do
		(cd "$d" && find . -type f ! -name '*.log' -print | LC_ALL=C sort | xargs sha256sum)
	done
}

# ---------------------------------------------------------------- build
gate_build() {
	CL=$G/clean-out
	L=$G/build
	rm -rf "$CL" "$L"
	mkdir -p "$CL/cores" "$L"
	# the archives' producers may relink at any time: copy each under its lock
	for c in $CORES; do
		flock "$(lock_for "$c")" cp "$OUT/cores/$c.a" "$OUT/cores/$c.info" "$CL/cores/"
		# the archive's I-cache order, if it has one: the shipped link uses
		# it, and the layout pins (layout/<core>-frog2000.pins) assume it
		if [ -f "$OUT/cores/$c.order" ]; then flock "$(lock_for "$c")" cp "$OUT/cores/$c.order" "$CL/cores/"; fi
	done
	flock "$OUT/cores/.lrc-link.lock" cp "$OUT/cores/lrc.a" "$CL/cores/"
	flock "$OUT/cores/.lrc-link.lock" cp "$OUT/cores/quicknes-base.a" "$OUT/cores/quicknes-base.info" "$CL/cores/"
	(cd "$CL" && find . -type f | LC_ALL=C sort) > "$L/seed.txt"
	fail=
	for run in 1 2; do
		t0=$(date +%s)
		if ! OUT=$CL FROG2000_OUT=$CL BASELINE_DIR=$BASELINE_DIR sh "$BENCH/build.sh" > "$L/run$run.log" 2>&1; then
			tail -n 20 "$L/run$run.log"
			verdict build FAIL "bench/build.sh run $run failed (log $L/run$run.log)"
			return 1
		fi
		echo "run $run: $(($(date +%s) - t0)) s" >> "$L/times.txt"
		shalist "$CL/bench/device" "$CL/bench/qemu" > "$L/sha-run$run.txt"
		cp "$CL/bench/build-info.txt" "$L/build-info-run$run.txt"
	done
	if ! diff -u "$L/sha-run1.txt" "$L/sha-run2.txt" > "$L/sha-diff.txt"; then
		fail="$fail second-run-differs"
	fi
	# every output
	: > "$L/outputs.txt"
	for f in device/frogbench-run qemu/frogbench-run; do
		[ -x "$CL/bench/$f" ] && echo "present $f" >> "$L/outputs.txt" || { echo "MISSING $f" >> "$L/outputs.txt"; fail="$fail missing:$f"; }
	done
	for c in $CORES; do
		for k in device qemu; do
			f=$k/frogbench-$c-frog2000
			[ -x "$CL/bench/$f" ] && echo "present $f" >> "$L/outputs.txt" || { echo "MISSING $f" >> "$L/outputs.txt"; fail="$fail missing:$f"; }
		done
	done
	for b in $BASELINES; do
		f=$CL/bench/device/$b
		if [ ! -x "$f" ]; then
			echo "MISSING device/$b" >> "$L/outputs.txt"; fail="$fail missing:$b"
		elif [ -e "$f.rebuilt" ]; then
			echo "REBUILT device/$b (expected a copy)" >> "$L/outputs.txt"; fail="$fail rebuilt:$b"
		elif cmp -s "$f" "$BASELINE_DIR/$b"; then
			echo "present device/$b identical to $BASELINE_DIR/$b" >> "$L/outputs.txt"
		else
			echo "DIFFERS device/$b" >> "$L/outputs.txt"; fail="$fail differs:$b"
		fi
	done
	[ -s "$CL/bench/build-info.txt" ] || fail="$fail missing:build-info.txt"
	# audit.sh on every device binary
	: > "$L/audit.txt"
	n=0
	for f in "$CL"/bench/device/* "$CL"/bench/device/dev/*; do	# dev/: developer tools, not on the card
		case $f in *.rebuilt|*.tmp) continue ;; esac
		[ -f "$f" ] || continue
		n=$((n + 1))
		echo "== $(basename "$f"): $(file -b "$f" | cut -c1-110)" >> "$L/audit.txt"
		if ! "$FROG2000/tools/audit.sh" "$f" >> "$L/audit.txt" 2>&1; then
			echo "AUDIT FAILED" >> "$L/audit.txt"; fail="$fail audit:$(basename "$f")"
		fi
	done
	# layout pins (README-bench.txt "Layout pinning"): every anchor in place
	: > "$L/pins.txt"
	for c in $CORES; do
		pf=$BENCH/layout/$c-frog2000.pins
		[ -f "$pf" ] || { echo "no pins: $c" >> "$L/pins.txt"; continue; }
		if python3 "$BENCH/layout/pinlayout.py" check "$CL/bench/device/frogbench-$c-frog2000" "$pf" >> "$L/pins.txt" 2>&1; then
			echo "pins met: $c" >> "$L/pins.txt"
		else
			echo "PINS NOT MET: $c" >> "$L/pins.txt"; fail="$fail pins:$c"
		fi
	done
	# info: are $OUT's tested binaries the ones a clean build gives?
	: > "$L/same-as-out.txt"
	for f in device/frogbench-run $(for c in $CORES; do echo device/frogbench-$c-frog2000; done); do
		if cmp -s "$CL/bench/$f" "$OUT/bench/$f"; then s=identical; else s=different; fi
		echo "$f: $s to $OUT/bench/$f" >> "$L/same-as-out.txt"
	done

	# rebuild path: frogbench-quicknes-pic-O2 missing from BASELINE_DIR
	P=$G/baselines-partial
	rm -rf "$P"; mkdir -p "$P"
	for b in $BASELINES; do
		[ "$b" = frogbench-quicknes-pic-O2 ] || ln -s "$BASELINE_DIR/$b" "$P/$b"
	done
	rm -f "$CL/bench/device/frogbench-quicknes-pic-O2"
	if ! OUT=$CL FROG2000_OUT=$CL BASELINE_DIR=$P sh "$BENCH/build.sh" > "$L/run3-rebuild.log" 2>&1; then
		tail -n 20 "$L/run3-rebuild.log"
		fail="$fail rebuild-run-failed"
	else
		rb=$CL/bench/device/frogbench-quicknes-pic-O2
		if [ -x "$rb" ] && [ -e "$rb.rebuilt" ] && grep -q 'missing in .*: rebuilding from .*quicknes-base.a' "$L/run3-rebuild.log" &&
			"$FROG2000/tools/audit.sh" "$rb" > "$L/audit-rebuilt.txt" 2>&1; then
			echo "rebuilt frogbench-quicknes-pic-O2: $(cat "$rb.rebuilt"); audit ok" >> "$L/outputs.txt"
		else
			fail="$fail rebuild-path"
		fi
		# info: the rebuilt baseline against the repository's qemu baseline
		rom=$FROG2000/build/roms/nes
		rom=$(find "$rom" -maxdepth 1 -type f -iname '*.nes' 2>/dev/null | LC_ALL=C sort | head -n 1)
		if [ -n "$rom" ] && [ -x "$FROG2000/build/baseline/frogbench-quicknes-pic-O2" ]; then
			for tag in repo rebuilt; do
				b=$FROG2000/build/baseline/frogbench-quicknes-pic-O2
				[ $tag = rebuilt ] && b=$CL/bench/qemu/frogbench-quicknes-pic-O2
				"$QEMU" -cpu 24Kc "$b" "$rom" --warmup=60 --frames=240 2>/dev/null |
					grep '^hash=' | sed "s/^/$tag /" >> "$L/rebuilt-vs-repo.txt" || true
			done
		fi
	fi
	if [ -n "$fail" ]; then
		verdict build FAIL "$fail (logs $L)"
		return 1
	fi
	nb=$(grep -c '^present' "$L/outputs.txt")
	verdict build PASS "clean OUT seeded with $(wc -l < "$L/seed.txt") files; build.sh x2 byte-identical ($(wc -l < "$L/sha-run1.txt") files); $nb outputs present; audit.sh ok on $n device binaries; $(grep -c '^pins met' "$L/pins.txt") pinned layouts met; baselines identical to $BASELINE_DIR; rebuild path ok"
	# large outputs: keep the logs and sha lists only
	rm -rf "$CL" "$P"
}

# ---------------------------------------------------------------- main build
main_build() {
	for c in snes genesis; do	# the Super NES has no Z80: that core takes no notice of Z80=c
		VARIANT=ref1 CPU=c Z80=c PICTURE=c SOUND=c NOBENCH=1 sh "$FROG2000/cores/frog2000-$c/build.sh" > "$G/$c-ref1.log" 2>&1 && continue
		tail -n 20 "$G/$c-ref1.log"
		verdict main-build FAIL "cores/frog2000-$c/build.sh, the simple version (log $G/$c-ref1.log)"
		return 1
	done
	if ! sh "$BENCH/build.sh" > "$G/main-build.log" 2>&1; then
		tail -n 20 "$G/main-build.log"
		verdict main-build FAIL "bench/build.sh on $OUT (log $G/main-build.log)"
		return 1
	fi
	rm -f "$G/main-build.verdict"
}

# ---------------------------------------------------------------- static
gate_static() {
	if python3 "$HERE/run.py" static > "$G/static.log" 2>&1; then
		verdict static PASS "$(grep -o 'homebrew.fbench: 14 ROMs x 3: 42 jobs' "$G/static.log" | head -n 1) ($(grep -c '^  ok' "$G/static.log") checks ok)"
	else
		verdict static FAIL "$(grep '^FAILED' "$G/static.log" | head -n 3 | tr '\n' ' ')"
		return 1
	fi
}

# ---------------------------------------------------------------- qemu
gate_qemu() {
	t0=$(date +%s)
	if python3 "$HERE/run.py" > "$G/qemu.log" 2>&1; then rc=0; else rc=1; fi
	secs=$(($(date +%s) - t0))
	(cd "$EV" && rm -f getvar-*.txt real-*.txt save-*.txt player-*.txt player-argv.json numbering.txt summary-*.txt)
	# --frog2000: the GET_VARIABLE replies of each core's Frog2000 frogbench
	for c in $CORES; do
		[ -f "$WD/real/getvar-$c.txt" ] && cp "$WD/real/getvar-$c.txt" "$EV/getvar-$c.txt"
	done
	[ -f "$WD/real/summary.txt" ] && cp "$WD/real/summary.txt" "$EV/real-summary.txt"
	grep -E '^  (ok|FAIL|info) +real[ :]' "$G/qemu.log" > "$EV/real-checks.txt" || true
	# --save=: the BIOS dirs after the gpSP save runs
	if [ -d "$WD/save" ]; then
		for d in bios-frog2000 bios-frog20002 save-frog2000 save-frog20002 bios-base; do
			echo "$d: $(ls "$WD/save/$d" | tr '\n' ' ')"
		done > "$EV/save-dirs.txt"
	fi
	grep -E '^  (ok|FAIL|info) +save:' "$G/qemu.log" >> "$EV/save-dirs.txt" || true
	# player argv as logged by frogbench-run and as received by the stand-in
	if [ -f "$WD/player/results.txt" ]; then
		grep '^# exec' "$WD/player/results.txt" > "$EV/player-exec.txt" || true
		python3 -I -c '
import json, sys
for l in open(sys.argv[1]):
    r = json.loads(l)
    if r["kind"] == "player":
        print(json.dumps([r["argv0"]] + r["args"]))
' "$WD/player/standin.jsonl" > "$EV/player-argv.json" 2>/dev/null || true
	fi
	grep -E '^  (ok|FAIL|info) +player:' "$G/qemu.log" > "$EV/player-checks.txt" || true
	# results numbering and the summary table
	grep -E '^  (ok|FAIL|info) +numbering:' "$G/qemu.log" > "$EV/numbering.txt" || true
	[ -f "$WD/status/results.txt" ] && sed -n '/^## summary/,$p' "$WD/status/results.txt" > "$EV/summary-status.txt"
	grep -E '^  (ok|FAIL|info) +[a-z-]+: summary' "$G/qemu.log" > "$EV/summary-checks.txt" || true
	# G8 in the GBA Frog2000 core: hashes against the non-G8 build, the card
	grep -E '^  (ok|FAIL|info) +(g8|card)[ :(]' "$G/qemu.log" > "$EV/g8-checks.txt" || true
	[ -f "$WD/g8-card/results.txt" ] && sed -n '/^## summary/,$p' "$WD/g8-card/results.txt" > "$EV/summary-g8.txt"
	last=$(grep '^bench qemu tests:' "$G/qemu.log" || echo "no result line")
	if [ $rc = 0 ]; then
		verdict qemu PASS "$last ($secs s)"
	else
		verdict qemu FAIL "$last: $(grep '^FAILED' "$G/qemu.log" | head -n 3 | tr '\n' ' ')"
		return 1
	fi
}

# ---------------------------------------------------------------- mutations
gate_mutations() {
	if sh "$HERE/mutations.sh" > "$G/mutations.log" 2>&1; then
		verdict mutations PASS "$(tail -n 1 "$OUT/bench/mut/summary.txt")"
		cp "$OUT/bench/mut/summary.txt" "$EV/mutations-summary.txt"
		# the mutants' builds: keep diffs, verdicts and logs only
		find "$OUT/bench/mut" -type f \( -name frogbench-run -o -name 'frogbench-*-frog2000' -o -name '*.o' \) -delete
		find "$OUT/bench/mut" -mindepth 2 -maxdepth 2 -type d -name test -exec rm -rf {} +
	else
		verdict mutations FAIL "$(tail -n 1 "$OUT/bench/mut/summary.txt" 2>/dev/null || echo 'mutations.sh failed')"
		return 1
	fi
}

# ---------------------------------------------------------------- perfctr
gate_perfctr() {
	if sh "$HERE/perfctr_sim.sh" > "$G/perfctr.log" 2>&1; then
		verdict perfctr PASS "$(grep -c '^  ok ' "$G/perfctr.log") checks ($G/perfctr.log)"
	else
		verdict perfctr FAIL "$(grep '^  FAIL' "$G/perfctr.log" | head -n 2 | tr '\n' ' ')"
		return 1
	fi
}

# ---------------------------------------------------------------- qemusys
gate_qemusys() {
	t0=$(date +%s)
	if python3 "$HERE/qemu_bench.py" > "$G/qemusys.log" 2>&1; then rc=0; else rc=$?; fi
	secs=$(($(date +%s) - t0))
	last=$(grep '^qemu_bench:' "$G/qemusys.log" | tail -n 1)
	[ -f "$OUT/bench/qemu-sys/results.txt" ] && cp "$OUT/bench/qemu-sys/results.txt" "$EV/qemusys-results.txt"
	grep -E '^  (ok|FAIL) ' "$G/qemusys.log" > "$EV/qemusys-checks.txt" || true
	case $rc in
	0) verdict qemusys PASS "$last ($secs s; evidence $EV/qemusys-*.txt, screenshots $OUT/bench/qemu-sys/run)" ;;
	77) verdict qemusys SKIP "$last" ;;
	*) verdict qemusys FAIL "$last: $(grep '^  failed:' "$G/qemusys.log" | head -n 3 | tr '\n' ' ')"
	   return 1 ;;
	esac
}

# ---------------------------------------------------------------- powercut
gate_powercut() {
	t0=$(date +%s)
	if python3 "$HERE/qemu_powercut.py" > "$G/powercut.log" 2>&1; then rc=0; else rc=$?; fi
	secs=$(($(date +%s) - t0))
	last=$(grep '^qemu_powercut:' "$G/powercut.log" | tail -n 1)
	grep -E '^  (ok|FAIL|info) ' "$G/powercut.log" > "$EV/powercut-checks.txt" || true
	[ -f "$OUT/bench/qemu-powercut/r-reference/pc-001.txt" ] &&
		cp "$OUT/bench/qemu-powercut/r-reference/pc-001.txt" "$EV/powercut-reference-results.txt"
	case $rc in
	0) verdict powercut PASS "$last ($secs s; evidence $EV/powercut-checks.txt, runs $OUT/bench/qemu-powercut)" ;;
	77) verdict powercut SKIP "$last" ;;
	*) verdict powercut FAIL "$last: $(grep '^  failed:' "$G/powercut.log" | head -n 3 | tr '\n' ' ')"
	   return 1 ;;
	esac
}

st=0
if wanted build; then gate_build || st=1; fi
if wanted static || wanted qemu || wanted mutations; then
	main_build || { summary; exit 1; }
fi
if wanted static; then gate_static || st=1; fi
if wanted qemu; then gate_qemu || st=1; fi
if wanted mutations; then gate_mutations || st=1; fi
if wanted perfctr; then gate_perfctr || st=1; fi
if wanted qemusys; then gate_qemusys || st=1; fi
if wanted powercut; then gate_powercut || st=1; fi
summary
cat "$G/summary.txt"
echo "gates: $(grep -c ' PASS ' "$G/summary.txt")/$(grep -c . "$G/summary.txt") passed ($G/summary.txt)"
exit $st
