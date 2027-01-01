#!/bin/sh
# SPDX-License-Identifier: MIT
#
# bench/test/mutations.sh [NAME...]: mutation check of the bench
# tests.  Each mutation changes one rule in a private copy of
# frogbench-run.c (or frogbench.c), builds that copy for qemu-mipsel exactly
# as build.sh builds the real one, and runs the test that owns the rule
# (test/run.py TEST, or with "adv:" in front adversarial.py TEST) against
# it.  Job-file mutations (mutjob) change a
# private copy of homebrew.fbench instead
# (run.py with BENCH_JOBS_DIR=the copy): the old G8 job of the GBA games
# put back (G8 is in the Frog2000 GBA core ), a GBA job
# pointed at a binary the card does not carry or given other arguments,
# or left out.  The mutation is "caught" when that test
# fails.  The real sources and binaries are never touched; everything lives
# in $OUT/bench/mut/<name>/.
#
# Verdicts: $OUT/bench/mut/<name>/verdict and $OUT/bench/mut/summary.txt
# ("mutations: N/M caught").  Exit 0 when every mutation is caught.  The
# unmutated binaries' runs of the same tests are gates.sh's qemu gate.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
BENCH=$(cd "$HERE/.." && pwd)
FROG2000=$(cd "$BENCH/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
FROG2000_OUT=$OUT
export OUT FROG2000_OUT
# common.sh: TC, X, core_flags, LRINC (it creates only its usual $OUT dirs)
. "$FROG2000/cores/common.sh"
M=$OUT/bench/mut
FX=$OUT/bench/fx
mkdir -p "$M"

DEV_NOINC=$(sed 's/ -I[^ ]*//g' "$OUT/lib/frog.cflags")
HOSTCF=$(cat "$FX/lib/mipshost/frog.cflags")

build_run() { # SRC OUTBIN: the qemu (MIPS FROG_HOST) frogbench-run
	# shellcheck disable=SC2086
	${X}gcc $DEV_NOINC $HOSTCF -std=c11 -Wall -Wextra -c "$1" -o "$2.o"
	${X}gcc -static -no-pie -Wl,--gc-sections -o "$2" "$2.o" "$FX/lib/mipshost/libfrog.a" -lm 2>&1 |
		grep -v 'linking abicalls files with non-abicalls' || true
	test -x "$2"
}
build_fb() { # SRC CORE OUTBIN: a qemu frogbench-CORE-frog2000 (link-frogbench.sh flags)
	F="$(core_flags O2)"
	# shellcheck disable=SC2086
	${X}gcc $F -std=c11 -Wall -Wextra -I"$LRINC" -I"$FROG2000/lib/include" \
		-DFROGBENCH_CORE_ID="\"$2\"" -c "$1" -o "$3.o"
	# a core's failed operator new: exit 5 (player/oom.cpp, as link-frogbench.sh)
	# shellcheck disable=SC2086
	${X}g++ $F -std=c++17 -Wall -Wextra -c "$FROG2000/player/oom.cpp" -o "$3.oom.o"
	# shellcheck disable=SC2086
	${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$3" "$3.o" "$3.oom.o" "$OUT/cores/$2.a" \
		"$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm 2>&1 |
		grep -v 'linking abicalls files with non-abicalls' || true
	test -x "$3"
}

want=" $* "
: > "$M/summary.txt.tmp"

# mut NAME FILE TEST OLD NEW: OLD must occur exactly once in FILE.
mut() {
	name=$1 file=$2 test=$3
	[ "$want" = "  " ] || case $want in *" $name "*) ;; *) return 0 ;; esac
	d=$M/$name
	rm -rf "$d"; mkdir -p "$d/fb"
	cp "$BENCH/$file" "$d/$file"
	if ! OLD=$4 NEW=$5 python3 -I -c '
import os, sys
p = sys.argv[1]
s = open(p).read()
n = s.count(os.environ["OLD"])
if n != 1:
    sys.exit("mutation pattern found %d times" % n)
open(p, "w").write(s.replace(os.environ["OLD"], os.environ["NEW"]))
' "$d/$file" 2> "$d/apply.log"; then
		echo "$name: NOT APPLIED ($(cat "$d/apply.log"))" | tee "$d/verdict"
		echo "$name NOT-APPLIED" >> "$M/summary.txt.tmp"
		return 0
	fi
	diff -u "$BENCH/$file" "$d/$file" > "$d/mutation.diff" || true
	if [ "$file" = frogbench-run.c ]; then
		build_run "$d/$file" "$d/frogbench-run" > "$d/build.log" 2>&1
		set -- "BENCH_RUN=$d/frogbench-run"
	else
		# the mutated frogbench for quicknes; the other cores keep theirs
		for c in gambatte-frog2000 genesis-frog2000 genesis-ref1 snes-frog2000 snes-ref1 gpsp_multicore-frog2000; do
			ln -sf "$OUT/bench/qemu/frogbench-$c" "$d/fb/frogbench-$c"
		done
		build_fb "$d/$file" quicknes "$d/fb/frogbench-quicknes-frog2000" > "$d/build.log" 2>&1
		set -- "BENCH_FB_DIR=$d/fb" "BENCH_BASE_DIR=$OUT/bench/qemu"
	fi
	case $test in
	adv:*) script=adversarial.py ;;
	*) script=run.py ;;
	esac
	if env "$@" BENCH_FB_SRC="$d/frogbench.c" BENCH_TEST_DIR="$d/test" python3 "$HERE/$script" "${test#adv:}" > "$d/test.log" 2>&1; then
		echo "$name: SURVIVED ($test passed)" > "$d/verdict"
		echo "$name SURVIVED test=$test" >> "$M/summary.txt.tmp"
	else
		fails=$(grep '^FAILED:' "$d/test.log" | head -n 3 | tr '\n' ' ')
		echo "$name: CAUGHT by $test: $fails" > "$d/verdict"
		echo "$name CAUGHT test=$test $fails" >> "$M/summary.txt.tmp"
	fi
	cat "$d/verdict"
}

# player argv: --bench=F,W in the wrong order
mut bench_order frogbench-run.c player \
	'"--bench=%u,%u", frames, warmup' '"--bench=%u,%u", warmup, frames'
# results numbering: names compared case-sensitively (FAT is not)
mut results_case frogbench-run.c numbering \
	'if (strncasecmp(p, job_name, len) || p[len]' 'if (strncmp(p, job_name, len) || p[len]'
# rom: resolution: exact letter case only
mut resolve_case frogbench-run.c parse \
	'if (!found[0] && !strcasecmp(de->d_name, comp))' 'if (0 && !found[0] && !strcasecmp(de->d_name, comp))'
# the clock is redrawn (and the pad/ADC read) while the player owns the screen
mut player_redraw frogbench-run.c player \
	'			if (!jb.player && !jb.tool) {' '			if (1) {'
# a baseline killed by SIGABRT after std::bad_alloc stays signal=6, not nomem
mut badalloc_nomem frogbench-run.c status \
	'WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT && r->bad_alloc' 'WIFSIGNALED(status) && 0 && r->bad_alloc'
# summary table: mean in the wrong unit
mut summary_mean frogbench-run.c status \
	'"%.3f", r->mean_us / 1000.0);' '"%.3f", r->mean_us / 100.0);'
# headless jobs get the real BIOS dir (gpSP-style save writes land in it)
mut bios_in_place frogbench-run.c bios \
	'			jb.argv[na++] = jb.a_sysdir;' '			jb.argv[na++] = jb.tok[i];'
# the results file descriptor is inherited by every job (no O_CLOEXEC)
mut results_cloexec frogbench-run.c status \
	'O_RDWR | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC' 'O_RDWR | O_CREAT | O_EXCL | O_APPEND'
# the results file opened write-only: frogbench-run cannot pread a job's
# output back, so every job is "no result" (the stale s08 snapshot's bug)
mut results_wronly frogbench-run.c status \
	'O_RDWR | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC' 'O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC'
# after B: the final screen counts the not-run jobs as run ("Stopped: 44
# of 44 run", the showcase bug)
mut stop_counts frogbench-run.c stop \
	'snprintf(line, n, "Stopped: %u of %u run", pg.ran, pg.total);' \
	'snprintf(line, n, "Stopped: %u of %u run", pg.done + pg.notrun, pg.total);'
# the recent-results panel lists skipped / not-run rows again
mut recent_skipped frogbench-run.c stop \
	'if (res[i].state == ST_OK || res[i].state == ST_FAIL)' 'if (1)'
# jobs after a stop are counted (and shown) as skipped
mut notrun_as_skip frogbench-run.c stop \
	'	r->state = ST_NOTRUN;' '	r->state = ST_SKIP;'
# B on the caption is ignored: the player starts anyway
mut caption_b_ignored frogbench-run.c stop \
	'if (pad_events(now) & FROG_BTN_B) {' 'if (0 && (pad_events(now) & FROG_BTN_B)) {'
# no caption before a player job
mut caption_off frogbench-run.c caption \
	'c = show_caption(jb.tear && caption_ms == CAPTION_MS ? TEAR_CAPTION_MS :
							 caption_ms);' 'c = 0;'
# the progress screen is drawn over the caption before the player starts
mut caption_overdrawn frogbench-run.c caption \
	'run_job(timeout_s, r, jb.player && caption_ms > 0);' 'run_job(timeout_s, r, 0);'
# the caption inside the job's timed window
mut caption_timed frogbench-run.c caption \
	'	start = frog_now_us();' '	start = pg.job_start;'
# no "# result" line per job
mut result_missing frogbench-run.c durable \
	'emit_result(jn, r);' '(void)jn;'
# the "# result" line not fsynced before the job-end mark
mut result_nosync frogbench-run.c durable \
	'		sync_out();
		pg.done++;' '		pg.done++;'
# the results folder not fsynced after the file is created
mut resdir_nosync frogbench-run.c durable \
	'(void)fsync(dfd);' '(void)dfd;'
# CUTOFF during a player job's caption: the final screen names the job
# that never started instead of explaining the stop
mut caption_cutoff_job frogbench-run.c batt \
	'					pg.bin = NULL;
					frog_mark("bench battery cutoff: stopped");' '					frog_mark("bench battery cutoff: stopped");'
# a live list that the battery ended closes its explanation at once
mut battery_end_closes frogbench-run.c batt \
	'hold_s < 0 && live_jobs && !cutoff;' 'hold_s < 0 && live_jobs;'
# what was written before the battery fell stays in memory, for the kernel to write later
mut cutoff_unsynced frogbench-run.c batt \
	'	sync();
	empty_dir(RUN_TMP, 0);' '	if (!cutoff)
		sync();
	empty_dir(RUN_TMP, 0);'
# a finished live list keeps its screen on until the battery is flat
mut battery_never_closes frogbench-run.c batt \
	'		if (forever && batt.level == FROG_BATT_CUTOFF)' '		if (0)'
# the job that the battery ended still gets its last lines on the card
mut cutoff_writes frogbench-run.c batt \
	'	if (out_fd < 0 || cutoff)' '	if (out_fd < 0)'
# a crashed Frog2000 headless binary is run a second time too (its crash hidden)
mut retry_frog2000 frogbench-run.c retry \
	'jb.player || jb.tool || job_is_frog2000_headless() ||' 'jb.player || jb.tool ||'
# the second run of a crashed baseline inherits the first run's files
mut retry_dirty_dir frogbench-run.c retry \
	'		job_dir_again();
		(void)run_job_once' '		(void)run_job_once'
# a failed job without its kernel messages
mut klog_dropped frogbench-run.c retry \
	'		klog_emit(klog);' '		(void)0;'
# a headless state job run without its state (from power-on)
mut state_not_passed frogbench-run.c state \
	'		snprintf(jb.a_state, sizeof(jb.a_state), "--state=%s", jb.state);
		jb.argv[na++] = jb.a_state;
		state_record();' '		state_record();'
# a missing state counted as a failure
mut nostate_failed frogbench-run.c state \
	'		r->state = ST_SKIP;
		snprintf(r->status, sizeof(r->status), "no-state");' '		r->state = ST_FAIL;
		snprintf(r->status, sizeof(r->status), "no-state");'
# the state file's SHA-256 over all but the last byte of each read
mut state_sha_short frogbench-run.c state \
	'sha256_update(&s, buf, (size_t)n);' 'sha256_update(&s, buf, (size_t)n - 1);'
# a player state job loses its --pad= script (no input, unlike its twin)
mut player_pad_dropped frogbench-run.c state \
	'			jb.argv[na++] = jb.a_pad;' '			(void)0;'
# adversarial.py: zips unpacked in the small RAM disk again, not on the card
mut zip_in_ram frogbench-run.c adv:zip \
	'FROG_BENCH_DIR "/tmp"  ' 'RUN_TMP "/zip"  '
# a name no file system takes is not replaced
mut zip_long_name frogbench-run.c adv:zip \
	' || strlen(ib) > NAME_MAX ||' ' ||'
# a job file of exactly the limit counts as too long
mut jobfile_limit frogbench-run.c adv:jobfile \
	'	if (len > MAX_JOBFILE)' '	if (len >= MAX_JOBFILE)'
# the core's own numbers are not printed
mut core_stats_lost frogbench.c adv:stats \
	'core_stats %s' 'core stats %s'
# --frog2000 answers from another core's table
mut frog2000_table frogbench.c real \
	'v->value = frog_core_option(FROGBENCH_CORE_ID, v->key);' 'v->value = frog_core_option("gambatte", v->key);'

# mutjob NAME FILE TEST PYEXPR: FILE (homebrew.fbench) in a private copy of the job files, rewritten by the Python
# expression PYEXPR (of s, the text; re is imported), which must change it.
mutjob() {
	name=$1 file=$2 test=$3
	[ "$want" = "  " ] || case $want in *" $name "*) ;; *) return 0 ;; esac
	d=$M/$name
	rm -rf "$d"; mkdir -p "$d/jobs"
	cp "$BENCH"/*.fbench "$BENCH"/README-*.txt "$d/jobs/"
	if ! EXPR=$4 python3 -I -c '
import os, re, sys
p = sys.argv[1]
s = open(p).read()
t = eval(os.environ["EXPR"], {"re": re, "s": s})
if t == s:
    sys.exit("mutation changed nothing")
open(p, "w").write(t)
' "$d/jobs/$file" 2> "$d/apply.log"; then
		echo "$name: NOT APPLIED ($(cat "$d/apply.log"))" | tee "$d/verdict"
		echo "$name NOT-APPLIED" >> "$M/summary.txt.tmp"
		return 0
	fi
	diff -u "$BENCH/$file" "$d/jobs/$file" > "$d/mutation.diff" || true
	if env BENCH_JOBS_DIR="$d/jobs" BENCH_TEST_DIR="$d/test" python3 "$HERE/run.py" "$test" > "$d/test.log" 2>&1; then
		echo "$name: SURVIVED ($test passed)" > "$d/verdict"
		echo "$name SURVIVED test=$test" >> "$M/summary.txt.tmp"
	else
		fails=$(grep '^FAILED:' "$d/test.log" | head -n 3 | tr '\n' ' ')
		echo "$name: CAUGHT by $test: $fails" > "$d/verdict"
		echo "$name CAUGHT test=$test $fails" >> "$M/summary.txt.tmp"
	fi
	cat "$d/verdict"
}

# the old G8 job put back after each GBA Frog2000 headless job
mutjob g8_job_readded homebrew.fbench static \
	're.sub(r"(?m)^frogbench-gpsp_multicore-frog2000 (.*)\n", lambda m: m.group(0) + "frogbench-gpsp_multicore-g8 " + m.group(1) + "\n", s)'
# ... which the card no longer carries (mksd.sh's check, through run.py card)
mutjob g8_job_readded_card homebrew.fbench card \
	're.sub(r"(?m)^frogbench-gpsp_multicore-frog2000 (.*)\n", lambda m: m.group(0) + "frogbench-gpsp_multicore-g8 " + m.group(1) + "\n", s)'
# the GBA Frog2000 jobs run the old G8 binary instead
mutjob gba_bin_g8 homebrew.fbench static \
	's.replace("frogbench-gpsp_multicore-frog2000 ", "frogbench-gpsp_multicore-g8 ")'
# the homebrew GBA Frog2000 jobs without --frog2000 (not the player's options)
mutjob gba_args_differ homebrew.fbench static \
	're.sub(r"(?m)^(frogbench-gpsp_multicore-frog2000 \S+) --frog2000", r"\1", s)'
# homebrew.fbench without its GBA Frog2000 jobs (the real-run test)
mutjob gba_homebrew_removed homebrew.fbench g8 \
	're.sub(r"(?m)^frogbench-gpsp_multicore-frog2000 .*\n", "", s)'

total=$(grep -c . "$M/summary.txt.tmp" || true)
caught=$(grep -c ' CAUGHT ' "$M/summary.txt.tmp" || true)
echo "mutations: $caught/$total caught" >> "$M/summary.txt.tmp"
mv -f "$M/summary.txt.tmp" "$M/summary.txt"
tail -n 1 "$M/summary.txt"
[ "$caught" = "$total" ] && [ "$total" -gt 0 ]
