#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/test/mutations.sh: each mutation is applied to a COPY of the
# player sources ($OUT/player/mut/<name>/src; the real sources are never
# touched), built, and the test that must catch it is run against the
# mutant.  A mutation is CAUGHT when that test fails.  Exit 0 when every
# mutation is caught.
#
#   m1-chord-window   chord.h FROG_CHORD_WINDOW 3 -> 2        chord_test (host)
#   m2-badge-oversize player.c: no badge on the oversized GE    run.py badgepaths (quicknes,
#                     path                                     FB_H=200)
#   m3-cutoff-write   saves.c: SRAM flush ignores CUTOFF        run.py battery (gambatte)
#   m4-pad-offset     player.c: GB pillarbox offset 16 -> 15    run.py geometry (gambatte)
#   m5-av-enable-3    player.c: GET_AUDIO_VIDEO_ENABLE always   av_enable_test.py (quicknes)
#                     answers 3 (render-skip never reaches
#                     the core)
#   m6-pause-icons    pausemenu.c: no row icons                 run.py pause (gambatte)
#   m7-pause-hint     pausemenu.c: no hint line                 run.py pause (gambatte)
#   m8-cutoff-save-on player.c: Save State stays selectable     run.py battery (gambatte)
#                     at CUTOFF
#   m9-pause-batt-    player.c: the open menu does not follow   run.py pausebatt (gambatte)
#      static         the battery (Save not greyed when CUTOFF
#                     is reached while paused)
#   m10-old-autosave  saves.h: the old policy (hash every 30    run.py autosave (gambatte)
#                     frames, 120 quiet frames, at most one
#                     flush per 30 s)
#   m11-no-busy       saves.c: no busy flush (a game that       run.py autosave (gambatte)
#                     keeps writing is never saved)
#   m12-no-low-edge   player.c: no flush on entering LOW        run.py battedge (gambatte)
#   m13-cutoff-create saves.c: the CUTOFF edge flush may        run.py battedge (gambatte)
#                     create a container
#   m14-old-pause-    pausemenu.c: the old hint "A to confirm,  run.py pause (gambatte)
#      hint           Start+Select back" instead of "A Confirm
#                     B Back"
#   m15-no-b-resume   player.c: B no longer leaves the pause    run.py pause (gambatte)
#                     menu
#   m16-no-chord-     player.c: Start+Select no longer leaves   run.py pause (gambatte)
#      resume         the pause menu
#   m17-padded-cpu-   player.c: an RGB565 frame with a padded   run.py gepath
#      copy           pitch goes down the CPU row copy again    (pce_fast)
#                     (the PC Engine's 1024 bytes for 256 dots)
#   m18-pacer-catch-  sf2000_pacer.c: the timeline is rebased  run.py pace (snes)
#      up             only after 3 lost frames (catch-up
#                     bursts, docs/design.md §6.8 says never)
#   m19-benchpad-     player.c: the --bench-pad phase is       run.py benchstate (quicknes)
#      phase          counted one frame late (frogbench.c's
#                     parse_pad semantics broken)
#   m21-m22           see the comments at each
#   m23-no-reseed     player.c: driver repairs ignored         ratectl.py repair (snes)
#   m25-no-start-     player.c: a failed START is not retried  ratectl.py startfail (snes)
#      retry
#   m26-no-glitch-    player.c: one too-low delay reading      ratectl.py repair (snes)
#      hold           sustains at once
#   m27-slow-health-  player.c: health read once a second      ratectl.py repair (snes)
#      poll           even while the queue is off
#   m28..m47          the save state's picture, see the comments at each
#                     (run.py preview and previewslow, gambatte)
#   m48..m53          the buttons while the pause menu opens (pausemenu_test,
#                     host)
#   m54..m83          the four slots and the menu that stays open after a save,
#                     see the comments at each (pausemenu_test, statepic_test,
#                     host; run.py slots, live and previewslow, gambatte)
#   m84, m85          quick presses made from memory while the menu opens
#                     (pausemenu_test, host)
#   m86..m92          cartridges without a battery, see the comments at each
#                     (run.py workram, snes)
#   m93..m95          Master System and Game Gear, see the comments at each
#                     (run.py sega8, genesis)
#   m99, m100         what the player may change in the frontend's code,
#                     see the comment there (diffcheck.py)
#   m96..m98          PC Engine, see the comments at each (run.py pce,
#                     pce_fast)
#   m101..m105        the way of the sound to the driver, see the comments at
#                     each (run.py tone, quicknes and gambatte)
#   m106, m107        the saves of the first card's Super NES core, see the
#                     comments at each (run.py firstcard, snes)
#   m108..m110        the pad with six buttons and the core's reason for not
#                     taking a game, see the comments at each (run.py pad6 and
#                     refused, genesis)
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
PLAYER=$(cd "$HERE/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
export OUT
M=$OUT/player/mut
LIBH=$OUT/player/fx/lib/host
caught=0 total=0

# Without the helpers of gates.sh step 4 the tests end with an error of their
# own, and every mutant would look caught.
for f in "$OUT/player/test/tools" "$LIBH/frog.cflags"; do
	[ -f "$f" ] || { echo "mutations.sh: no $f: run sh player/test/gates.sh first" >&2; exit 1; }
done

# mutate NAME FILE PYTHON-OLD PYTHON-NEW: copy the sources, replace exactly
# one occurrence (fails loudly if the target text moved).
mutate() {
	name=$1 file=$2 old=$3 new=$4
	rm -rf "$M/$name"
	mkdir -p "$M/$name"
	cp -r "$PLAYER" "$M/$name/src"
	rm -rf "$M/$name/src/test"
	python3 - "$M/$name/src/$file" "$old" "$new" <<'EOF' || exit 1
import sys
p, old, new = sys.argv[1:4]
s = open(p).read()
if s.count(old) != 1:
    sys.exit("mutations.sh: %r found %d times in %s" % (old, s.count(old), p))
open(p, "w").write(s.replace(old, new))
EOF
}

verdict() {
	name=$1 rc=$2 what=$3
	total=$((total + 1))
	if [ "$rc" -eq 77 ]; then # the test was skipped: it says nothing about the mutant
		echo "NOT RUN   $name ($what)"
	elif [ "$rc" -ne 0 ]; then
		caught=$((caught + 1))
		echo "CAUGHT    $name ($what)"
	else
		echo "SURVIVED  $name ($what)"
	fi
}

qemu_mutant() {
	name=$1 core=$2
	PLAYER_SRC=$M/$name/src PLAYER_OUT=$M/$name/out PLAYER_QEMU_ONLY=1 \
		sh "$PLAYER/build.sh" "$core" > "$M/$name/build.log" 2>&1 ||
		{ cat "$M/$name/build.log"; echo "mutations.sh: $name did not build"; exit 1; }
}

# m1: the chord window 3 -> 2 frames.
mutate m1-chord-window chord.h '#define FROG_CHORD_WINDOW 3u' '#define FROG_CHORD_WINDOW 2u'
gcc -std=c11 -Wall -Wextra -O2 -I"$M/m1-chord-window/src" $(cat "$LIBH/frog.cflags") \
	"$HERE/chord_test.c" "$M/m1-chord-window/src/chord.c" -o "$M/m1-chord-window/chord_test" ||
	exit 1
"$M/m1-chord-window/chord_test" > "$M/m1-chord-window/test.log" 2>&1
verdict m1-chord-window $? "chord_test: $(tail -n 1 "$M/m1-chord-window/test.log")"

# m2: the badge is not submitted on the oversized (two-stage) GE path.
mutate m2-badge-oversize player.c '		if (badge_visible)
			ge_submit_badge();
		if (raw_batch_active && hcge_batch_end(&raw_batch, 0) < 0)
			return -1;
		if (ge_sync("scaled") < 0)' '		if (raw_batch_active && hcge_batch_end(&raw_batch, 0) < 0)
			return -1;
		if (ge_sync("scaled") < 0)'
qemu_mutant m2-badge-oversize quicknes
python3 "$HERE/run.py" --core quicknes --test badgepaths --quiet \
	--player "$M/m2-badge-oversize/out/qemu/frog2000-quicknes" --results "$M/m2-badge-oversize/results" > "$M/m2-badge-oversize/test.log" 2>&1
verdict m2-badge-oversize $? "run.py badgepaths: $(grep -c '^FAIL' "$M/m2-badge-oversize/test.log") failed checks"

# m3: the SRAM flush ignores CUTOFF (writes the SD at CUTOFF).
mutate m3-cutoff-write saves.c '	if (cutoff) {
		frog_mark("sram flush refused why=%s cutoff", why);' '	if (cutoff < 0) {
		frog_mark("sram flush refused why=%s cutoff", why);'
qemu_mutant m3-cutoff-write gambatte
python3 "$HERE/run.py" --core gambatte --test battery --quiet \
	--player "$M/m3-cutoff-write/out/qemu/frog2000-gambatte" --results "$M/m3-cutoff-write/results" > "$M/m3-cutoff-write/test.log" 2>&1
verdict m3-cutoff-write $? "run.py battery: $(grep -c '^FAIL' "$M/m3-cutoff-write/test.log") failed checks"

# m4: the GB pillarbox offset is one pixel off.
mutate m4-pad-offset player.c '		pad_x = 16;' '		pad_x = 15;'
qemu_mutant m4-pad-offset gambatte
python3 "$HERE/run.py" --core gambatte --test geometry --quiet \
	--player "$M/m4-pad-offset/out/qemu/frog2000-gambatte" --results "$M/m4-pad-offset/results" > "$M/m4-pad-offset/test.log" 2>&1
verdict m4-pad-offset $? "run.py geometry: $(grep -c '^FAIL' "$M/m4-pad-offset/test.log") failed checks"

# m5: GET_AUDIO_VIDEO_ENABLE always answers 3 (video on), so render-skip
# never reaches the core (run.py t_skip alone does not see this).
mutate m5-av-enable-3 player.c '		*(int *)data = av_skip ? 2 : 3;' '		*(int *)data = 3;'
qemu_mutant m5-av-enable-3 quicknes
python3 "$HERE/av_enable_test.py" --core quicknes \
	--player "$M/m5-av-enable-3/out/qemu/frog2000-quicknes" --results "$M/m5-av-enable-3/results" > "$M/m5-av-enable-3/test.log" 2>&1
verdict m5-av-enable-3 $? "av_enable_test.py: $(grep -c '^FAIL' "$M/m5-av-enable-3/test.log") failed checks"

# runq NAME CORE TEST: build the qemu mutant, run one run.py test on it.
runq() {
	name=$1 core=$2 t=$3
	qemu_mutant "$name" "$core"
	python3 "$HERE/run.py" --core "$core" --test "$t" --quiet \
		--player "$M/$name/out/qemu/frog2000-$core" --results "$M/$name/results" > "$M/$name/test.log" 2>&1
	verdict "$name" $? "run.py $t: $(grep -c '^FAIL' "$M/$name/test.log") failed checks"
}

# m6: the pause rows lose their icons.
mutate m6-pause-icons pausemenu.c '		draw_icon(c, FROG_PAUSE_ICON_X, y + (FROG_PAUSE_ROW_H - FROG_PAUSE_ICON) / 2,
			  icons[i], disabled);' '		(void)draw_icon;
		(void)icons;'
runq m6-pause-icons gambatte pause

# m7: no "A Confirm  B Back" hint line.
mutate m7-pause-hint pausemenu.c '	draw_hint(c);
}' '	(void)draw_hint;
}'
runq m7-pause-hint gambatte pause

# m8: Save State stays selectable at CUTOFF (the old behaviour).
mutate m8-cutoff-save-on player.c '	if (!cutoff_now())
		enabled |= FROG_PAUSE_BIT(FROG_PAUSE_SAVE);' '	enabled |= FROG_PAUSE_BIT(FROG_PAUSE_SAVE);'
runq m8-cutoff-save-on gambatte battery

# m9: the open menu ignores the battery.
mutate m9-pause-batt-static player.c '		if (pause_rows()) {
			pause_present();
			pause_rows_mark();' '		if (0) {
			pause_present();
			pause_rows_mark();'
runq m9-pause-batt-static gambatte pausebatt

# m10: the old SRAM autosave policy (docs/design.md 6.6 before this change).
mutate m10-old-autosave saves.h '#define FROG_SRAM_HASH_FRAMES 15u
#define FROG_SRAM_QUIET_FRAMES 60u
#define FROG_SRAM_BUSY_FRAMES 600u
#define FROG_SRAM_BUCKET 4u
#define FROG_SRAM_REFILL_US 10000000u' '#define FROG_SRAM_HASH_FRAMES 30u
#define FROG_SRAM_QUIET_FRAMES 120u
#define FROG_SRAM_BUSY_FRAMES 0xffffffffu
#define FROG_SRAM_BUCKET 1u
#define FROG_SRAM_REFILL_US 30000000u'
runq m10-old-autosave gambatte autosave

# m11: a game that never stops writing SRAM is never flushed.
mutate m11-no-busy saves.c '			frame - S.dirty_since >= FROG_SRAM_BUSY_FRAMES) {' '			0) {'
runq m11-no-busy gambatte autosave

# m12: entering LOW does not flush.
mutate m12-no-low-edge player.c '		if (!low_seen)
			edges |= FROG_SRAM_EDGE_LOW;' '		(void)low_seen;'
runq m12-no-low-edge gambatte battedge

# m13: the CUTOFF edge flush may create a container (directory + FAT
# writes at CUTOFF).
mutate m13-cutoff-create saves.c '	if (in_place_only) {
		(void)frog_sram_wait();' '	if (in_place_only && 0) {
		(void)frog_sram_wait();'
runq m13-cutoff-create gambatte battedge

# m14: an older hint text and colours instead of the launcher-style one.
mutate m14-old-pause-hint pausemenu.c '	draw_hint(c);
}' '	(void)draw_hint;
	{
		static const char *const part[] = { "A", " to confirm, ", "Start+Select", " back" };
		int x = FROG_PAUSE_X + (FROG_PAUSE_W -
			frog_text_width("A to confirm, Start+Select back", FROG_FONT_8x16)) / 2;
		unsigned k;

		for (k = 0; k < 4; k++)
			x += frog_text(c, x, FROG_PAUSE_HINT_Y, part[k],
				       (k & 1) ? FROG_C_DIM : FROG_C_TEXT, FROG_FONT_8x16);
	}
}'
runq m14-old-pause-hint gambatte pause

# m15: B does not resume (only Start+Select does).
mutate m15-no-b-resume player.c '		if ((pressed & FROG_BTN_B) ||
				((watch.held & both) == both && (pressed & both))) {' '		if (((watch.held & both) == both && (pressed & both))) {'
runq m15-no-b-resume gambatte pause

# m16: Start+Select does not resume (only B does).
mutate m16-no-chord-resume player.c '		if ((pressed & FROG_BTN_B) ||
				((watch.held & both) == both && (pressed & both))) {' '		(void)both;
		if ((pressed & FROG_BTN_B)) {'
runq m16-no-chord-resume gambatte pause

# m17: a padded RGB565 pitch is CPU-copied again (the old path).
mutate m17-padded-cpu-copy player.c '	if (((host.format == RETRO_PIXEL_FORMAT_RGB565 &&
			pitch >= (size_t)width * sizeof(uint16_t)) ||' '	if (((host.format == RETRO_PIXEL_FORMAT_RGB565 &&
			pitch == (size_t)width * sizeof(uint16_t)) ||'
runq m17-padded-cpu-copy pce_fast gepath

# m18: the pacer keeps the timeline through 2 lost frames (catch-up).
mutate m18-pacer-catch-up sf2000_pacer.c '	if (late_ns >= (uint64_t)pacer->frame_ns) {' '	if (late_ns >= 3u * (uint64_t)pacer->frame_ns) {'
runq m18-pacer-catch-up snes pace

# m19: the bench pad script's phase one frame late (states.fbench player jobs).
mutate m19-benchpad-phase player.c '			    (f - bench_script[i].phase) % bench_script[i].period <' '			    (f - bench_script[i].phase + 1) % bench_script[i].period <'
runq m19-benchpad-phase quicknes benchstate

# m20 went with the pause menu's row for the sound.

# m21: a sustain does not switch the rate control to its recovery regime
# (an 83% core is then stretched by 1 % only and refilled more often).
mutate m21-no-starved player.c '	frog_ratectl_starved(&ratectl);
}' '}'
qemu_mutant m21-no-starved snes
python3 "$HERE/ratectl.py" --player "$M/m21-no-starved/out/qemu/frog2000-snes" \
	--only slow83 > "$M/m21-no-starved/test.log" 2>&1
verdict m21-no-starved $? "ratectl.py slow83: $(grep -c '^FAIL' "$M/m21-no-starved/test.log") failed checks"

# m22: resume does not prepare the stream again.
mutate m22-no-resume-start player.c '		int rc = frog_pcm_prepare(&host.pcm);' '		int rc = 0;'
runq m22-no-resume-start gambatte pause

# m23: the player ignores the driver's repairs (no reseed, no catch-up).
mutate m23-no-reseed player.c '		snd_repair_pending = 0;
		frog_ratectl_reseed(&ratectl);' '		snd_repair_pending = 0;'
qemu_mutant m23-no-reseed snes
python3 "$HERE/ratectl.py" --player "$M/m23-no-reseed/out/qemu/frog2000-snes" \
	--only repair > "$M/m23-no-reseed/test.log" 2>&1
verdict m23-no-reseed $? "ratectl.py repair: $(grep -c '^FAIL' "$M/m23-no-reseed/test.log") failed checks"

# m25: a failed START is never retried (silent until the next pause).
mutate m25-no-start-retry player.c '		if (now_us - snd_retry_us < 1000000u)
			return;' '		return;'
qemu_mutant m25-no-start-retry snes
python3 "$HERE/ratectl.py" --player "$M/m25-no-start-retry/out/qemu/frog2000-snes" \
	--only startfail > "$M/m25-no-start-retry/test.log" 2>&1
verdict m25-no-start-retry $? "ratectl.py startfail: $(grep -c '^FAIL' "$M/m25-no-start-retry/test.log") failed checks"

# m26: a single too-low delay reading (pointer glitch) triggers a repeat
# block and the recovery regime at once (QEMU frozen-at-ms: sustains).
mutate m26-no-glitch-hold player.c '	if (!snd_low_held && prev_delay >= 0) {' '	if (0) {'
qemu_mutant m26-no-glitch-hold snes
python3 "$HERE/ratectl.py" --player "$M/m26-no-glitch-hold/out/qemu/frog2000-snes" \
	--only repair > "$M/m26-no-glitch-hold/test.log" 2>&1
verdict m26-no-glitch-hold $? "ratectl.py repair: $(grep -c '^FAIL' "$M/m26-no-glitch-hold/test.log") failed checks"

# m27: health polled once a second only (a repair is seen up to 1 s late,
# after the recovery regime has dipped the pitch).
mutate m27-slow-health-poll player.c '			labs(q - (long)ratectl.target) > 2L * ratectl.band ? 2 : 0);' '			labs(q - (long)ratectl.target) > 2L * ratectl.band ? 0 : 0);'
qemu_mutant m27-slow-health-poll snes
python3 "$HERE/ratectl.py" --player "$M/m27-slow-health-poll/out/qemu/frog2000-snes" \
	--only repair > "$M/m27-slow-health-poll/test.log" 2>&1
verdict m27-slow-health-poll $? "ratectl.py repair: $(grep -c '^FAIL' "$M/m27-slow-health-poll/test.log") failed checks"

# m28: any picture beside the state is shown, whatever state it names.
mutate m28-pic-any statepic.c '	return len == sizeof(*p) && !memcmp(p->tag, want, sizeof(want));' '	return len == sizeof(*p);'
runq m28-pic-any gambatte preview

# m29: a picture is written at CUTOFF.
mutate m29-pic-cutoff player.c '	if (pic_sending || !picture_due() || cutoff_now())' '	if (pic_sending || !picture_due())'
runq m29-pic-cutoff gambatte preview

# m30: the first picture after a load is taken.
mutate m30-pic-first player.c '#define PIC_AFTER 4u ' '#define PIC_AFTER 1u '
runq m30-pic-first gambatte preview

# m31: a live job makes pictures.
mutate m31-pic-live player.c '	spic.on = !live_s && state_cap;' '	spic.on = state_cap != 0;'
runq m31-pic-live gambatte preview

# m32: the preview trusts the newest header without reading the payload.
mutate m32-pic-unchecked player.c '	while (!spic.s[i].sound) {' '	while (0) {'
runq m32-pic-unchecked gambatte preview

# m33: Save State does not take the screen's picture.
mutate m33-pic-not-taken player.c '	spic.src = NULL;
	spic.grabbed = 1;' '	spic.src = NULL;'
runq m33-pic-not-taken gambatte preview

# m34: a battery save on a full card does not take the picture's place.
mutate m34-pic-no-room saves.c '	if (rc != -ENOSPC || !spare[0])' '	if (1 || rc != -ENOSPC || !spare[0])'
runq m34-pic-no-room gambatte preview

# m35: a due battery save waits, in the game, for the picture under way.
mutate m35-pic-due-waits saves.c '		if (S.writing || lent.on)
			return; /* the next' '		if (S.writing)
			return; /* the next'
runq m35-pic-due-waits gambatte previewslow

# m36: so does the save of a battery edge.
mutate m36-pic-edge-waits saves.c '	if (S.writing || lent.on)
		S.pending =' '	if (S.writing)
		S.pending ='
runq m36-pic-edge-waits gambatte previewslow

# m37: a blank screen is taken.
mutate m37-pic-blank player.c '	if (frog_pic_blank(src' '	if (0 && frog_pic_blank(src'
runq m37-pic-blank gambatte previewslow

# m38: a picture wanted for a state is still taken after another was saved.
mutate m38-pic-still-wanted player.c '		if (i == spic.want)
			spic.wanted = 0;' ''
runq m38-pic-still-wanted gambatte previewslow

# m39: the picture does not let a due battery save go first.
mutate m39-pic-first-in-line player.c '(spic.waited > PIC_SRAM_WAIT || !frog_sram_dirty())' '1'
runq m39-pic-first-in-line gambatte previewslow

# m40: the menu is its own picture when the game has drawn nothing.
mutate m40-pic-of-menu player.c '(source && staged() == spic.menu_staged)' '0'
runq m40-pic-of-menu gambatte previewslow

# m41: the menu waits for the picture under way.
mutate m41-pic-menu-waits player.c '	if (!spic.src)
		return;
' '	if (!spic.src)
		return;
	picture_wait();
'
runq m41-pic-menu-waits gambatte previewslow

# m42: a picture and the battery save after it share the watchdog's time.
mutate m42-pic-one-alarm player.c '		picture_wait();
		hang_arm();
	}
	(void)frog_sram_flush_sync' '		picture_wait();
	}
	(void)frog_sram_flush_sync'
runq m42-pic-one-alarm gambatte previewslow

# m43: a header that could not be read: the other half is taken for the newest.
mutate m43-pic-unread player.c '		spic.s[i].looked = r.unread;' '		spic.s[i].looked = 0;'
runq m43-pic-unread gambatte preview

# m44: on a full card only the picture of this game gives way.
mutate m44-pic-own-only saves.c 'sys < FROG_SYS_COUNT && freed < need' 'sys < 0'
runq m44-pic-own-only gambatte previewslow

# m45: at the edge to CUTOFF the game waits for the picture under way.
mutate m45-pic-cutoff-waits player.c '		if (!pic_sending) /* else' '		if (1) /* else'
runq m45-pic-cutoff-waits gambatte previewslow

# m46: a state and the picture written before it share the watchdog's time.
mutate m46-pic-state-alarm player.c '		(void)frog_sram_wait();
		hang_arm();
		if (spic.on)' '		(void)frog_sram_wait();
		if (spic.on)'
runq m46-pic-state-alarm gambatte previewslow

# m47: a picture wanted for one state is taken after another was loaded.
mutate m47-pic-wrong-name player.c '	spic.wanted = 0;
	if (!same' '	if (!same'
runq m47-pic-wrong-name gambatte previewslow

# menuh NAME OLD NEW: a mutant of pausemenu.c against its host unit test.
menuh() {
	mutate "$1" pausemenu.c "$2" "$3"
	gcc -std=c11 -Wall -Wextra -O2 -I"$M/$1/src" $(cat "$LIBH/frog.cflags") "$HERE/pausemenu_test.c" \
		"$M/$1/src/pausemenu.c" "$LIBH/libfrog.a" -lm -o "$M/$1/pausemenu_test" || exit 1
	"$M/$1/pausemenu_test" > "$M/$1/test.log" 2>&1
	verdict "$1" $? "pausemenu_test: $(tail -n 1 "$M/$1/test.log")"
}

# m48: a stretch without a look at the pad raises no doubt.
menuh m48-keys-no-doubt '		p->blind_us = now_us;
	if (now_us - p->last_us > p->longest_us)' '		p->blind_us = 0;
	if (now_us - p->last_us > p->longest_us)'
# m49: A and B count before the menu is on the screen.
menuh m49-keys-unseen '		pressed &= ~(FROG_BTN_A | FROG_BTN_B);' '		(void)0;'
# m50: the end of the chord closes the menu.
menuh m50-keys-chord '		pressed &= ~(FROG_BTN_START | FROG_BTN_SELECT);' '		(void)0;'
# m51: the newest press first.
menuh m51-keys-order 'p->n ? p->press[0] : 0' 'p->n ? p->press[p->n - 1] : 0'
# m52: a press while the menu was busy raises no doubt.
menuh m52-keys-busy '	if (n < p->n)
		p->blind_us = p->last_us;
' ''
# m53: a press there is no room for raises no doubt.
menuh m53-keys-full '		p->blind_us = now_us; /* no room: lost */' '		(void)0;'
# m84: arrows in quick succession do not carry the doubt on; m85: a held one does.
menuh m84-keys-burst '		p->blind_us = now_us; /* the presses before it may be missing */' '		(void)0;'
menuh m85-keys-held '(held & ~p->held & (' '(held & ('

# m54: no way round from slot 4 to slot 1.
menuh m54-slot-no-wrap '(slot - 1 + dir + FROG_PAUSE_SLOTS) % FROG_PAUSE_SLOTS + 1' 'slot + dir < 1 ? 1 : slot + dir > FROG_PAUSE_SLOTS ? FROG_PAUSE_SLOTS : slot + dir'
# m55: B pressed during a save is thrown away.
menuh m55-keys-none-kept 'p->press[i] & keep' '0 && keep'

# m56: the preview keeps the picture of the slot before.
mutate m56-slot-other-pic player.c '		spic.pic[menu.slot].px };' '		spic.pic[spic.used].px };'
runq m56-slot-other-pic gambatte slots

# m57: Save State writes the slot used last, not the one shown.
mutate m57-slot-save-used player.c '	rc = state_save(menu.slot);' '	rc = state_save(spic.used);'
runq m57-slot-save-used gambatte slots

# m58: so does Load State read.
mutate m58-slot-load-used player.c '	if (state_load(menu.slot) == 0)' '	if (state_load(spic.used) == 0)'
runq m58-slot-load-used gambatte slots

# m59: looking at a slot is remembered as using it.
mutate m59-slot-look-kept player.c '	menu.slot = slot;
	menu.status = NULL;' '	menu.slot = slot;
	state_used(slot);
	menu.status = NULL;'
runq m59-slot-look-kept gambatte slots

# m60: the slot is not kept over a restart.
mutate m60-slot-not-kept player.c '	spic.tell = spic.on && i != spic.noted;' '	spic.tell = 0;'
runq m60-slot-not-kept gambatte slots

# m61: its file is written at every save.
mutate m61-slot-always-written player.c '	spic.tell = spic.on && i != spic.noted;' '	spic.tell = spic.on;'
runq m61-slot-always-written gambatte slots

# m62: any number in the file is taken.
mutate m62-slot-file-unchecked player.c '	for (i = 0; r == 0 && len == sizeof(got) && i < FROG_SLOTS; i++) {' '	for (i = 0; i < FROG_SLOTS; i++) {
		(void)r;
		memcpy(got, "FSLT\3\0\0", 8);'
runq m62-slot-file-unchecked gambatte slots

# m63: Load State follows the chosen slot alone: an empty one greys it out.
mutate m63-slot-load-row player.c '	if (state_any())
		enabled' '	if (spic.s[menu.slot].known)
		enabled'
runq m63-slot-load-row gambatte slots

# m64: A on an empty slot is a failed load.
mutate m64-slot-empty-fails player.c '	if (!state_look(menu.slot) && !shown) {' '	if (0 && !shown) {'
runq m64-slot-empty-fails gambatte slots

# m65: A after "State saved" saves once more.
mutate m65-saved-again player.c 'menu.row == FROG_PAUSE_SAVE && menu.status == state_is_saved' '0'
runq m65-saved-again gambatte slots

# m66: "State saved" stays when the slot changes.
mutate m66-saved-stays player.c '	menu.slot = slot;
	menu.status = NULL;' '	menu.slot = slot;'
runq m66-saved-stays gambatte slots

# m67: the menu closes after a save.
mutate m67-save-closes player.c '				pause_save();' '			{
				pause_save();
				result = PAUSE_RESUMED;
			}'
runq m67-save-closes gambatte slots

# m68: "State saved" for a save that failed.
mutate m68-fail-unsaid player.c '	pause_status(rc ? "Could not save" : state_is_saved);' '	pause_status(state_is_saved);'
runq m68-fail-unsaid gambatte slots

# m69: the picture beside "State saved" is still the old one.
mutate m69-saved-old-pic player.c '	memcpy(spic.pic[i].px, spic.shot, sizeof(spic.shot));' '	(void)spic.shot;'
runq m69-saved-old-pic gambatte slots

# m70: only the first slot is looked for a state.
mutate m70-slot-first-only player.c '	for (i = 0; i < spic.slots && !state_any(); i++)' '	for (i = 0; 0; i++)'
runq m70-slot-first-only gambatte slots

# m71: on a full card only pictures of slot 1 give way.
mutate m71-room-slot1 saves.c 'frog_pic_name(' '!strcmp(".pic", '
runq m71-room-slot1 gambatte slots

# m72: the slot number is not on the screen while its files are read.
mutate m72-slot-late player.c '	menu.status = NULL;
	pause_present();
}' '	menu.status = NULL;
	(void)state_check(slot);
	(void)state_check(slot);
	pause_present();
}'
runq m72-slot-late gambatte slots

# m73: a benchmark or live job has the slots too.
mutate m73-live-slots player.c '	spic.slots = live_s ? 1 : FROG_SLOTS;' '	spic.slots = FROG_SLOTS;'
runq m73-live-slots gambatte live

# m74: the slot's file that could not be read is taken for one that is not there.
mutate m74-slot-unread-kept player.c '	if (r != -ENOENT)' '	if (r > 0)'
runq m74-slot-unread-kept gambatte slots

# m75: the second state saved in one menu gets no picture.
mutate m75-one-picture-a-menu player.c '	memcpy(spic.pic[i].px, spic.shot, sizeof(spic.shot));' '	memcpy(spic.pic[i].px, spic.shot, sizeof(spic.shot));
	spic.grabbed = 0;'
runq m75-one-picture-a-menu gambatte slots

# m76: the picture made after a load goes to slot 1.
mutate m76-wanted-slot1 player.c '	spic.want = i;' '	spic.want = 0;'
runq m76-wanted-slot1 gambatte slots

# m77: B pressed during a save that failed closes the menu over the message.
mutate m77-fail-keeps-b player.c 'frog_pausepad_drop(&watch, rc ? 0 : FROG_BTN_B' 'frog_pausepad_drop(&watch, FROG_BTN_B'
runq m77-fail-keeps-b gambatte slots

# m78: B pressed during a save that went well is lost.
mutate m78-save-drops-b player.c 'frog_pausepad_drop(&watch, rc ? 0 : FROG_BTN_B | FROG_BTN_START | FROG_BTN_SELECT)' 'frog_pausepad_drop(&watch, 0)'
runq m78-save-drops-b gambatte slots

# m79: "State saved" stays when CUTOFF moves the cursor.
mutate m79-jump-keeps-saved player.c '		menu.status = NULL;
		if (menu.enabled)' '		if (menu.enabled)'
runq m79-jump-keeps-saved gambatte slots

# m80: an A meant for the row before counts for the one the cursor had to go to.
mutate m80-jump-takes-a player.c 'monotonic_us() - menu.jumped_us < PAUSE_JUMP_US' '0'
runq m80-jump-takes-a gambatte slots

# m81: what is said about a failed load is gone when the cursor has to move.
mutate m81-jump-unsaid player.c '	(void)pause_rows(); /* first: what is said stays when the cursor has to move */
	menu.status = status;' '	menu.status = status;
	(void)pause_rows();'
runq m81-jump-unsaid gambatte slots

# m82: Quit Game does not wait for what is still to be written: the slot used last
# is lost behind a slow picture.
mutate m82-quit-no-wait player.c 'for (n = 0; n <= SLOT_FILE; n++) {' 'for (n = 0; n < 0; n++) {'
runq m82-quit-no-wait gambatte previewslow

# m83: an A after a time without a look at the pad replaces the state.
mutate m83-doubt-ignored player.c '				frog_pausepad_doubt(&watch, monotonic_us())) {' '				0 && frog_pausepad_doubt(&watch, monotonic_us())) {'
runq m83-doubt-ignored gambatte slots

# m86: the header's type decides, not the CRC: a changed game that saves is hit.
mutate m86-by-type saves.c '		work_ram |= crc == no_battery[i];' '		work_ram |= crc || no_battery[i];'
runq m86-by-type snes workram

# m87: one of the known cartridges is wrong in the list.
mutate m87-one-crc saves.c '0xb48ca238' '0xb48ca239'
runq m87-one-crc snes workram

# m88: only the first of the list is looked at.
mutate m88-first-only saves.c 'i < sizeof(no_battery) / sizeof(no_battery[0]); i++' 'i < 1; i++'
runq m88-first-only snes workram

# m89: a copier header is taken for a part of the game.
mutate m89-copier-header saves.c '		p += 512;
		size -= 512;' '		size -= 512;'
runq m89-copier-header snes workram

# m90: what is known is not acted on.
mutate m90-still-written saves.c '		S.active = 0;
		frog_mark("sram work-ram");
		return 0;' '		frog_mark("sram work-ram");'
runq m90-still-written snes workram

# m91: a save that is there is not loaded any more.
mutate m91-old-not-loaded saves.c '	if (!total) {' '	if (!total || work_ram) {'
runq m91-old-not-loaded snes workram

# m92: only the Super FX games are looked up, not those with an SA-1.
mutate m92-no-sa1 saves.c '(p[0x7fd6] & 0xf0) != 0x30' '1'
runq m92-no-sa1 snes workram

# m93: the two systems get the buttons of a Genesis pad.
mutate m93-sega8-pad padmap.c '		return DPAD | FROG_BTN_B | FROG_BTN_A | FROG_BTN_START;' '		return DPAD | FROG_BTN_Y | FROG_BTN_B | FROG_BTN_A | FROG_BTN_START;'
runq m93-sega8-pad genesis sega8

# m94: the Game Gear is one more handheld with the Game Boy's border.
mutate m94-gg-border player.c '	if (sys_id == FROG_SYS_GB || sys_id == FROG_SYS_GBC) {' '	if (sys_id == FROG_SYS_GB || sys_id == FROG_SYS_GBC || sys_id == FROG_SYS_GG) {'
runq m94-gg-border genesis sega8

# m95: a save of the Game Gear carries the number of the Master System.
mutate m95-sega8-number player.c '	state_id.system = (uint32_t)sys_id;' '	state_id.system = sys_id == FROG_SYS_GG ? FROG_SYS_SMS : (uint32_t)sys_id;'
runq m95-sega8-number genesis sega8

# m96: PC Engine gets no more buttons than the two it was sold with.
mutate m96-pce-pad padmap.c '	case FROG_SYS_PCE:
		/*' '	case FROG_SYS_PCE:
		return DPAD | FROG_BTN_B | FROG_BTN_A | FROG_BTN_START | FROG_BTN_SELECT;
		/*'
runq m96-pce-pad pce_fast pce

# m97: a picture that is wider than the screen loses its right side in place of being made smaller.
mutate m97-wide-cut player.c '		HCGERectangle scaled_source = { 0, 0, (int)width, (int)height };' '		HCGERectangle scaled_source = { 0, 0, width > out_w ? (int)out_w : (int)width, (int)height };'
runq m97-wide-cut pce_fast pce

# m98: every battery memory is cut to the 2 KiB that most PC Engine games have.
mutate m98-pce-2k saves.c '	S.cap = frog_sram_cap(sys, total);' '	S.cap = sys == FROG_SYS_PCE ? 2048 : frog_sram_cap(sys, total);'
runq m98-pce-2k pce_fast pce

# m99, m100: diffcheck.py against the changed sources: a line in the picture's
# way to the drawing engine that is not on the list; one of the list is missing.
mutate m99-ge-unlisted player.c '	(void)follow_finish();
	if (ge_down || (host.ge_pending && ge_sync("page") < 0))' '	(void)follow_finish();
	host.ge_presented = 0;
	if (ge_down || (host.ge_pending && ge_sync("page") < 0))'
mutate m100-ge-lost player.c '	(void)follow_finish();
	if (ge_down || (host.ge_pending && ge_sync("page") < 0))' '	if (ge_down || (host.ge_pending && ge_sync("page") < 0))'
for name in m99-ge-unlisted m100-ge-lost; do
	python3 "$HERE/diffcheck.py" --player "$M/$name/src" > "$M/$name/test.log" 2>&1
	verdict $name $? "diffcheck.py: $(grep '^FAIL' "$M/$name/test.log" | sed 's/.*\[//; s/\]$//' | tr '\n' ' ')"
done

# m101: 32 kHz goes through straight lines again.
mutate m101-tone-lines player.c '	if (host.audio_rate == 32000u && !snd_safe)' '	if (host.audio_rate == 32001u && !snd_safe)'
runq m101-tone-lines quicknes tone

# m102: the table of 32 kHz for every rate.
mutate m102-tone-all player.c '	if (host.audio_rate == 32000u && !snd_safe)' '	if (!snd_safe)'
runq m102-tone-all gambatte tone

# m103: only until the first pause.
mutate m103-tone-pause player.c '		host.resampler.dc_acc = keep.dc_acc;
		audio_tone();' '		host.resampler.dc_acc = keep.dc_acc;'
runq m103-tone-pause quicknes tone

# m104: behind a pause the wave does not go on where it was.
mutate m104-tone-wave player.c '		host.resampler.dc_acc = keep.dc_acc;
' ''
runq m104-tone-wave quicknes tone

# m105: the wave from before goes on behind Load State.
mutate m105-tone-load player.c '		host.resampler.dc_acc = 0; /* the wave from before the load does not go on */
' ''
runq m105-tone-load quicknes tone

# m106: the saves carry the name of the core that runs, not the one that the first card knows.
mutate m106-save-name player.c '"%s", sysinfo->save_core);' '"%s", sysinfo->core);'
runq m106-save-name snes firstcard

# m107: a state of whatever version of the core is taken.
mutate m107-any-abi player.c '	state_id.core_abi = FROG_CORE_ABI;' '	state_id.core_abi = 0;'
runq m107-any-abi snes firstcard

# m108: the Genesis gets the three buttons of its first pad: no punches in Street Fighter II.
mutate m108-three-buttons padmap.c '		return DPAD | FROG_BTN_Y | FROG_BTN_B | FROG_BTN_A | FROG_BTN_L |
			FROG_BTN_X | FROG_BTN_R | FROG_BTN_START;' '		return DPAD | FROG_BTN_Y | FROG_BTN_B | FROG_BTN_A | FROG_BTN_START;'
runq m108-three-buttons genesis pad6

# m109: nobody hears why the core does not take a game.
mutate m109-no-reason player.c '		if (!loading_game || !message || !message->msg)' '		if (1 || !message || !message->msg)'
runq m109-no-reason genesis refused

# m110: the core's reason is a mark for the tests only, the log on the card does not have it.
mutate m110-no-log player.c '	if (!core_said[0] || bench_mode)' '	if (1 || !core_said[0])'
runq m110-no-log genesis refused

echo "mutations: $caught/$total caught"
[ "$caught" -eq "$total" ]
