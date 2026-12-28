#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""player/test/diffcheck.py: the player against the frontend it forks.

    diffcheck.py [-v] [FRONTEND_DIR]

FRONTEND_DIR defaults to $FROG2000_WORK/frog2k-linux-frontend.  Compares
player/player.c with src/main.c function by function, and
sf2000_pacer.[ch] with the frontend's, and checks:

  1. every docs/design.md 6.2 removal: the feature's code is in main.c and is gone
     from player.c (comments stripped);
  2. the GE present path, the raw ALSA path and the pacer are unchanged
     except for the listed additions: the battery-badge overlay (6.7), the
     padded-geometry software-framebuffer guard (6.9), the lateness getter
     (6.8), the 6.2 removals inside them (fast-forward/uncapped audio
     suppression, the READY_MARKER comment, the evdev open, the start-up
     framebuffer clear), and round 7's waits: no wait of 1 s for the engine
     is left, each goes through ge_sync() (6.11 "Drawing engine");
  3. lists every other changed, removed and added function (-v: with diffs).
Exit status 0 when 1 and 2 hold.
"""
import difflib
import os
import re
import sys

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
PLAYER = os.path.dirname(HERE)
WORK = os.environ.get("FROG2000_WORK", FROG2000 + "/build/in")

FAILS = []


def say(ok, msg):
    print("%s %s" % ("ok  " if ok else "FAIL", msg))
    if not ok:
        FAILS.append(msg)


def strip_comments(src):
    src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def funcs(src):
    """Top-level function definitions: name -> body text (K&R brace style)."""
    # noinline only keeps main's stack frame (test/layout-player.sh)
    lines = src.replace("static __attribute__((noinline)) ", "static ").split("\n")
    out = {}
    i = 0
    while i < len(lines):
        l = lines[i]
        m = re.match(r"^(?:static\s+|extern\s+)?[A-Za-z_][\w\s\*]*?\*?\b(\w+)\s*\(", l)
        if m and not l.rstrip().endswith(";") and not l.startswith(("#", " ", "\t")):
            j = i
            while j < len(lines) and lines[j] != "{" and not lines[j].rstrip().endswith(";"):
                j += 1
            if j < len(lines) and lines[j] == "{":
                k = j
                while k < len(lines) and lines[k] != "}":
                    k += 1
                out[m.group(1)] = "\n".join(lines[i:k + 1])
                i = k + 1
                continue
        i += 1
    return out


def changes(a, b):
    """(removed, added) stripped non-blank lines of the a -> b diff."""
    rem, add = [], []
    for l in difflib.unified_diff(a.split("\n"), b.split("\n"), lineterm="", n=0):
        if l.startswith(("---", "+++", "@@")):
            continue
        t = l[1:].strip()
        if not t:
            continue
        (rem if l[0] == "-" else add).append(t)
    return rem, add


# ---------------------------------------------------------------- 6.2
# (item, regex that must match main.c code, regex that must not match
# player.c code)
REMOVALS = [
    ("logd handshake / log flush", r"sf2000_log_flush\s*\(", r"sf2000_log_flush|logd"),
    ("logd identity hash", r"log_frontend_identity|fnv1a_file", r"log_frontend_identity|fnv1a_file"),
    ("per-frame core-run alarm", r"alarm\s*\(\s*CORE_RUN_TIMEOUT_SECONDS", r"CORE_RUN_TIMEOUT_SECONDS"),
    ("metrics window / telemetry file", r"start_metrics_logging|METRICS_PATH|reset_metric_window",
     r"start_metrics_logging|METRICS_PATH|reset_metric_window|metrics_fd|frame_tail_"),
    ("START+RIGHT log flush", r"\"START\+RIGHT", r"START\+RIGHT"),
    ("READY_MARKER", r"READY_MARKER", r"READY_MARKER|sf2000-frontend-ready"),
    ("evdev input", r"/dev/input/event|sf2000_input_open", r"/dev/input|sf2000_input_"),
    ("in-game options UI", r"register_core_options|change_pause_value|draw_pause_menu",
     r"register_core_options|change_pause_value|draw_pause_menu|core_options\["),
    ("fast-forward / frameskip menus", r"fast_forward_rate|frameskip_counter",
     r"fast_forward_rate|frameskip_counter|\bframeskip\b"),
    ("uncapped mode", r"set_uncapped_mode|uncapped_mode", r"set_uncapped_mode|uncapped_mode"),
    ("numbered state slots", r"save_state_slot|load_state_slot|state_slot",
     r"save_state_slot|load_state_slot|state_slot|SAVE_STATE_SLOTS"),
    ("SF2KST01 state format", r"\"SF2KST01\"", r"SF2KST01"),
    ("in-loop fsync", r"\bfsync\s*\(", r"\bfsync\s*\("),
    ("/proc/cmdline switches", r"\"/proc/cmdline\"", r"/proc/cmdline|cmdline_has_uncapped|cmdline_benchmark"),
]


def check_removals(main_src, player_src):
    mc, pc = strip_comments(main_src), strip_comments(player_src)
    print("== docs/design.md 6.2 removals (code, comments stripped)")
    for name, there, gone in REMOVALS:
        lm = [mc[:m.start()].count("\n") + 1 for m in re.finditer(there, mc)]
        lp = [pc[:m.start()].count("\n") + 1 for m in re.finditer(gone, pc)]
        say(lm and not lp, "%-34s main.c lines %s; player.c %s" % (
            name, ",".join(map(str, lm[:4])) + ("..." if len(lm) > 4 else ""),
            "none" if not lp else "lines %s" % lp[:6]))
    # The start-up framebuffer clear: main() and open_platform() clear the
    # whole scanout once; the player clears only in cpu_present (as main.c).
    fm, fp = funcs(main_src), funcs(player_src)
    clr = r"memset\(host\.fb, 0, host\.fb_bytes\)"
    sm = [n for n in ("main", "open_platform") if re.search(clr, strip_comments(fm.get(n, "")))]
    sp = [n for n in fp if re.search(clr, strip_comments(fp[n]))]
    say(sm and sp == ["cpu_present"], "%-34s main.c in %s; player.c only in %s" % (
        "start-up framebuffer clear", "+".join(sm), "+".join(sp)))
    # The replacement watchdog: alarm(5) re-armed every 60 frames.
    say(re.search(r"HANG_REARM_FRAMES\s+60", player_src) and
        re.search(r"frame_no % HANG_REARM_FRAMES == 0", player_src),
        "%-34s player.c: alarm re-armed every 60 frames (hang_arm)" % "hang watchdog replacement")


# ---------------------------------------------------------------- device code
GE = ["xrgb8888_to_565", "rgb1555_to_565", "frame_hash", "ge_overlay_data_hash",
      "ge_prepare_fps_overlay", "cpu_present", "ge_submit_overlay", "ge_present",
      "ge_disable_cpu_fallback", "software_framebuffer", "finish_game_present",
      "ge_present_pause_frame", "write_pause_frame", "open_platform", "close_platform",
      "sf2000_video_vram", "sf2000_video_vram_fps"]
ALSA = ["audio_native_rate", "pcm_param_mask", "pcm_param_interval", "pcm_set_mask",
        "pcm_set_interval", "open_audio", "audio_flush", "audio_update_feedback",
        "audio_tail_push", "audio_queue", "audio_enqueue", "audio_declick_into",
        "audio_enqueue_repeat", "audio_tail_reset", "audio_refill_sustain", "audio_batch",
        "audio_sample", "pause_audio"]

# Allowed changes: function -> (reason, removed lines, added lines), each a
# list of stripped source lines (the complete set of changed lines).
ALLOWED = {
    "ge_present": (
        "6.7 badge overlay submitted in the present batch on the oversized and the "
        "direct/buffered paths; 6.2 READY_MARKER comment; 6.9 padded RGB565 pitch "
        "GE-staged",
        ["if (direct_raw && raw_overlay_count &&",
         "/* Make the first frame observable before publishing READY_MARKER. */",
         "pitch == (size_t)width * sizeof(uint16_t)) ||"],
        ["if (badge_visible &&",
         "hcge_batch_begin(host.ge, &raw_batch, raw_batch_nodes,",
         "(unsigned)(sizeof(raw_batch_nodes) / sizeof(raw_batch_nodes[0]))) == 0)",
         "raw_batch_active = 1;",
         "if (raw_batch_active)",
         "(void)hcge_batch_end(&raw_batch, 0);",
         "if (badge_visible)",
         "ge_submit_badge();",
         "if (raw_batch_active && hcge_batch_end(&raw_batch, 0) < 0)",
         "return -1;",
         "if (((direct_raw && raw_overlay_count) || badge_visible) &&",
         "if (badge_visible)",
         "ge_submit_badge();",
         "/* Make the first frame observable before the first-frame marker. */",
         # 6.9: RGB565 with a padded pitch (Snes9x 2005: 1024 bytes for 256
         # pixels) is GE-staged too, not CPU row-copied
         "pitch >= (size_t)width * sizeof(uint16_t)) ||",
         "*", "* RGB565 takes this path with a padded pitch too (the blit reads",
         "* src.pitch; pad_stage has staged Gambatte's 512-byte pitch this way on",
         "* the device since the first card).  Snes9x 2005 hands over 256x224",
         "* with a 1024-byte pitch (its buffer is 512 wide for hi-res): the CPU",
         "* row copy below cost it about 2.3 ms a frame on the device (bench",
         "* present_us 3.0 ms against QuickNES's 0.73 ms for the same 256x224",
         "* on this path; docs/design.md §6.9).",
         # a 16-bit pitch the GE cannot take (odd, over 0xfff pixels) stays
         # on the CPU row copy instead of failing the blit
         "/* the GE's pitch field: even, at most 0xfff pixels */",
         "(host.format == RETRO_PIXEL_FORMAT_XRGB8888 ||",
         "(!(pitch & 1u) && pitch / 2u <= 0xfffu)) &&",
         # 6.11 (display fix round 1): the previous page goes to the GMA
         # after the frame's CPU staging, before its stretch
         "/* The previous page goes to the GMA now, after this frame's CPU",
         "* staging work and before its stretch (docs/design.md §6.11, \"Cost\"). */",
         "flip_settle();"]),
    "ge_disable_cpu_fallback": (
        "6.7 the badge image lived in the freed GE slab: switch to its CPU copy",
        [],
        ["/* The badge lived in the freed slab: redraw it into the CPU copy. */",
         "host.ge_badge = NULL;", "host.ge_badge_phys = 0;", "badge.drawn = 0;",
         # round 5: its quarter-turned twin for the portrait pages
         "host.ge_badge_rot = NULL;", "host.ge_badge_rot_phys = 0;"]),
    "software_framebuffer": (
        "6.9 no core-owned GE framebuffer while the image is padded (pad_stage "
        "copies into the rotating GE sources)",
        ["if (!fb || !host.ge || !host.ge_buffers ||"],
        ["if (!fb || !host.ge || !host.ge_buffers || pad_geometry ||",
         # round 5: the portrait pages use the same surfaces
         "/* not while the pages are portrait: the turned picture is built in",
         "* these surfaces (ge_present_rot) */", "frog_flip_portrait() ||"]),
    "open_platform": (
        "6.7 112x16 badge carved from the overlay slab; 6.2 no evdev open, no "
        "start-up framebuffer clear",
        ["if (sf2000_input_open(&host.input, \"/dev/input/event0\") < 0)",
         "return -1;",
         "allocation_bytes = overlay_offset + overlay_left_bytes +",
         "overlay_right_bytes;",
         "memset(host.fb, 0, host.fb_bytes);",
         "#ifdef __mips__",
         "(void)cacheflush(host.fb, (int)host.fb_bytes, BCACHE);",
         "#endif"],
        ["size_t badge_offset;",
         "/* docs/design.md §6.7: the 112x16 badge after the strips, on its own",
         "* cache-line boundary (the slab stays under the 1 MiB GE limit). */",
         "badge_offset = (overlay_offset + overlay_left_bytes +",
         "overlay_right_bytes + GE_FPS_OVERLAY_ALIGN - 1u) &",
         "~(size_t)(GE_FPS_OVERLAY_ALIGN - 1u);",
         "allocation_bytes = badge_offset +",
         "GE_BADGE_WIDTH * GE_BADGE_HEIGHT * sizeof(uint16_t);",
         "host.ge_badge = (uint16_t *)((uint8_t *)allocation +",
         "badge_offset);",
         "host.ge_badge_phys = allocation_phys + (uint32_t)badge_offset;",
         # round 5: the badge's quarter-turned twin for the portrait pages
         "size_t badge_rot_offset;",
         "/* ... and its quarter-turned twin for the portrait pages, again",
         "* on its own cache lines (the slab is still under 1 MiB) */",
         "badge_rot_offset = (badge_offset +",
         "GE_BADGE_WIDTH * GE_BADGE_HEIGHT * sizeof(uint16_t) +",
         "GE_FPS_OVERLAY_ALIGN - 1u) &",
         "~(size_t)(GE_FPS_OVERLAY_ALIGN - 1u);",
         "allocation_bytes = badge_rot_offset +",
         "host.ge_badge_rot = (uint16_t *)((uint8_t *)allocation +",
         "badge_rot_offset);",
         "host.ge_badge_rot_phys = allocation_phys +",
         "(uint32_t)badge_rot_offset;",
         "/* No start-up framebuffer clear (docs/design.md §6.2): the launcher's",
         "* loading card stays until the first game frame. */"]),
    "close_platform": (
        "6.2 evdev removed; 6.11 the home scanout page back (with the last "
        "frame) before the GE closes",
        ["sf2000_input_close(&host.input);",
         # round 4: the stream through frog_snd (docs/design.md 6.5)
         "if (host.pcm_fd >= 0) {", "(void)ioctl(host.pcm_fd, SNDRV_PCM_IOCTL_DROP);",
         "close(host.pcm_fd);", "host.pcm_fd = -1;", "}"],
        ["/* Leave the home page scanned, with the last frame (docs/design.md §6.11);",
         "* before the GE goes (the copy uses it). */",
         "flip_home(1, \"exit\");",
         "frog_pcm_close(&host.pcm);", "if (snd_health_fd >= 0) {",
         "close(snd_health_fd);", "snd_health_fd = -1;", "}"]),
    "open_audio": (
        "6.5 ALSA silence top-up in the sw_params (the ring never holds old "
        "audio for SND0 to replay); 6.5 audio set-up flags (kernel 0009 "
        "profiles) before the open, stereo comment; rate tracking reset at open",
        ["* DAC is physically mono, so the stereo probe fails with EINVAL by",
         "* design and the mono fallback succeeds."],
        ["* speaker is mono: with the driver's stock setup (kernel 0009) the",
         "* stereo open succeeds and audio_flush writes the mono mix to both",
         "* channels, as the stock firmware feeds 2 channels; with the r3/r2",
         "* setups the stereo probe fails with EINVAL and mono succeeds.",
         "audio_setup_flags();",
         "audio_rate_control_reset(", "output_rate, 0);",
         "/*", "* Silence top-up (silence_size >= boundary,",
         "* threshold 0): ALSA zeroes every frame the",
         "* DMA engine has played, at each pointer update,",
         "* and the whole ring at prepare.  The ring then",
         "* never holds old audio that SND0 could replay",
         "* after an underrun (docs/design.md §6.5, kernel patch",
         "* 0007 does the same at a stop).", "*/",
         "software.silence_threshold = 0;",
         "software.silence_size = software.boundary;"]),
    "pause_audio": (
        "6.5 resume ramps the first block in from silence (declick); the rate "
        "tracking keeps its trim over a pause",
        ["if (resume)"],
        ["/* Keep the trim: the game's speed has not changed. */",
         "audio_rate_control_reset(0, 1);",
         "if (resume) {",
         "/* The stream restarts from silence: ramp the first converted",
         "* block in from 0 (audio_batch's declick), no step. */",
         "audio_sustaining = 1;", "}"]),
    "audio_batch": (
        "6.2 fast-forward/uncapped audio suppression removed; 6.5 the per-batch "
        "feedback step replaced by the rate tracking in audio_refill_sustain",
        ["if (uncapped_mode || fast_forward_rate > 1u) {",
         "audio_suppressed += frames > UINT_MAX - audio_suppressed ?",
         "UINT_MAX - audio_suppressed : (unsigned)frames;",
         "return frames;", "}", "audio_update_feedback();"], []),
    "audio_flush": (
        "6.5 an xrun no longer steps the resample rate up: the rate tracking "
        "keeps its trim and sees the low delay",
        ["if (hc15xx_resampler_set_output_rate(", "&host.resampler,",
         "host.audio_resample_rate +", "AUDIO_RATE_STEP(",
         "host.audio_resample_rate)) == 0)", "host.audio_resample_rate +=",
         "AUDIO_RATE_STEP(", "host.audio_resample_rate);",
         "host.audio_feedback_counter = 0;"],
        ["/* The ring restarts primed: the rate tracking",
         "* keeps its trim and sees the low delay. */",
         "audio_rate_control_reset(0, 1);"]),
    "audio_refill_sustain": (
        "6.5 rate tracking (audio_rate_control) on every delay reading; the "
        "sustain refill only below AUDIO_DELAY_SUSTAIN, once the stretch has "
        "not kept up",
        ["/* Refill only below the low water mark so a slow core triggers one",
         "* of repeats glued into every frame. */",
         "if ((unsigned)delay >= AUDIO_DELAY_LOW)"],
        ["audio_rate_control(delay);",
         "/* Refill only below the sustain mark so a slow core triggers one",
         "* of repeats glued into every frame, and only once the rate",
         "* tracking's stretch (AUDIO_STRETCH_MAX) has not kept up. */",
         "if ((unsigned)delay >= AUDIO_DELAY_SUSTAIN)"]),
    # Round 5: the gaps are faded silence, not repeats of the last audio,
    # so the repeat tail (audio_tail_push/audio_enqueue_repeat) is gone.
    "audio_queue": (
        "round 5: no repeat tail to feed (gaps are faded silence)",
        ["if (generated)", "audio_tail_push(samples, count);"], []),
    "audio_tail_reset": (
        "round 5: no repeat tail to reset; the 1 s zero-run counter instead",
        ["host.audio_tail_write = 0;", "host.audio_tail_count = 0;",
         "host.audio_tail_play = 0;", "audio_sustain_factor = 256u;"],
        ["audio_zero_run = 0;"]),
}

# main.c functions the player replaced on purpose: name -> reason.
REPLACED = {
    "audio_update_feedback": ("6.5 replaced by the rate control (lib frog_resample.c "
                              "frog_ratectl, round 4)", "frog_ratectl_update("),
    "audio_native_rate": ("6.5 round 4: the rate policy is frog_snd_rate (lib)",
                          "frog_snd_rate("),
    "pcm_param_mask": ("6.5 round 4: hw/sw params in frog_pcm_open (lib)", "frog_pcm_open("),
    "pcm_param_interval": ("6.5 round 4: hw/sw params in frog_pcm_open (lib)",
                           "frog_pcm_open("),
    "pcm_set_mask": ("6.5 round 4: hw/sw params in frog_pcm_open (lib)", "frog_pcm_open("),
    "pcm_set_interval": ("6.5 round 4: hw/sw params in frog_pcm_open (lib)", "frog_pcm_open("),
    "audio_tail_push": ("round 5: gaps are faded silence (audio_write_zeros), no repeat tail",
                        "audio_write_zeros("),
    "audio_enqueue_repeat": ("round 5: gaps are faded silence (audio_write_zeros), no "
                             "repeats", "audio_write_zeros("),
}

# The round-4 audio path (docs/design.md 6.5): the stream's set-up, writes, rate
# control and resampling moved to libfrog (frog_snd.c, frog_resample.c);
# these functions were rewritten around it.  Checked: the function exists
# and calls the named library entry point.
REWRITTEN = {
    "open_audio": "frog_pcm_open(",
    "audio_flush": "frog_pcm_write(",
    "audio_refill_sustain": "frog_ratectl_update(",
    "audio_batch": "frog_rs_stereo(",
    "pause_audio": "frog_pcm_prepare(",  # round 5: lazy START after the next present
}

PACER_ALLOWED_ADD = [
    "// Copyright (c) 2026 SF2000 Linux frontend contributors (frog2k-linux-frontend,",
    "// src/sf2000_pacer.c); Frog2000 adds last_late_ns and its getter.",
    "// include/sf2000_pacer.h); Frog2000 adds last_late_ns and its getter.",
    "pacer->last_late_ns = 0;", "pacer->last_late_ns = late_ns;",
    "uint64_t sf2000_pacer_last_late_ns(const struct sf2000_pacer *pacer)", "{",
    "return pacer->last_late_ns;", "}", "uint64_t last_late_ns;",
    "/* How late the last sf2000_pacer_step() found the frame (0 when on time). */",
    "uint64_t sf2000_pacer_last_late_ns(const struct sf2000_pacer *pacer);",
]


# Round 7: the lines of main.c's waits for the engine and of ge_sync()'s calls.
WAIT_OLD = [r".*hcge_engine_sync\(host\.ge\).*", r"host\.ge_pending = 0;", r"if \(host\.ge_pending.*",
            r"int sync_ret.*", r"if \(sync_ret < 0\) \{", r"char details\[96\];",
            r"snprintf\(details, sizeof\(details\),", r"log_kmsg\((details|\"GE oversized scale source).*",
            r'"GE oversized scale sync failed.*', r"sync_ret.*", r"return (-1|false);", r"[{}]",
            r"hcge_close_context\(host\.ge\);", r"if \(!hcge_blit\(host\.ge, &source, 0, 0\)( \|\|)?"]
WAIT_NEW = [r".*ge_sync\(\"\w+\"\).*", r"if \(!?\(?host\.ge_pending.*", r"if \(\(host\.ge_pending.*",
            r"if \(!host\.ge \|\| ge_down \|\| !host\.ge_buffers .*", r"return (-1|false);", r"[{}]",
            r"ge_stat\.\w+\+\+;", r"ge_irqs_base\(\);", r"ge_close\(\);",
            r"/\* The page waits for its latch: the engine is done with it.*",
            r"\* before it gets the next one \(and with the kept pictures\)\. \*/",
            r"if \(frog_screen_follow_pages\(\) && follow_plan\(.*", r"return follow_draw\(.*"]
WAIT_ALSO_OLD = ["if (!host.ge || !host.ge_buffers || width > GE_SOURCE_MAX_WIDTH ||"]


def not_waits(lines, patterns):
    return [l for l in lines if not any(re.fullmatch(p, l) for p in patterns)]


def multiset_ok(got, allowed):
    pool = list(allowed)
    for l in got:
        if l in pool:
            pool.remove(l)
        else:
            return False, l
    return True, None


def check_device_code(fm, fp, verbose):
    print("== GE present path and raw ALSA path: unchanged but for the listed additions")
    for group, names in (("GE", GE), ("ALSA", ALSA)):
        for n in names:
            if n not in fm:
                say(False, "%s %s: not found in main.c" % (group, n))
                continue
            if n not in fp:
                if n in REPLACED:
                    why, token = REPLACED[n]
                    say(any(token in body for body in fp.values()),
                        "%-4s %-26s replaced: %s" % (group, n, why))
                else:
                    say(False, "%s %s: missing from player.c" % (group, n))
                continue
            rem, add = changes(fm[n], fp[n])
            same = "identical" if not rem and not add else "only its waits changed (round 7)"
            if group == "GE":
                rem = [l for l in not_waits(rem, WAIT_OLD) if l not in WAIT_ALSO_OLD]
                add = not_waits(add, WAIT_NEW)
            if not rem and not add:
                say(True, "%-4s %-26s %s" % (group, n, same))
                continue
            if n in REWRITTEN:
                say(REWRITTEN[n] in fp[n], "%-4s %-26s rewritten (round 4, -%d +%d lines) "
                    "around libfrog %s)" % (group, n, len(rem), len(add), REWRITTEN[n]))
                continue
            if n not in ALLOWED:
                say(False, "%-4s %-26s changed (-%d +%d lines), not an allowed change" % (
                    group, n, len(rem), len(add)))
                continue
            why, arem, aadd = ALLOWED[n]
            ok_r, bad_r = multiset_ok(rem, arem)
            ok_a, bad_a = multiset_ok(add, aadd)
            say(ok_r and ok_a, "%-4s %-26s -%d +%d lines: %s%s" % (
                group, n, len(rem), len(add), why,
                "" if ok_r and ok_a else "  [unexpected: %r]" % (bad_r or bad_a)))
            if verbose:
                for l in difflib.unified_diff(fm[n].split("\n"), fp[n].split("\n"),
                                              "main.c:" + n, "player.c:" + n, lineterm="", n=1):
                    print("     " + l)
    waits = [n for n, b in fp.items() if "hcge_engine_sync(" in strip_comments(b)]
    say(waits == ["ge_sync"], "GE   hcge_engine_sync() only in ge_sync() %s" % waits)
    pf = fp.get("present_frame", "")
    say(all(x in pf for x in ("ge_present(", "ge_fault(", "ge_disable_cpu_fallback(", "cpu_present(")),
        "GE   present_frame(): the engine, once more after a fault, then the CPU")
    new_ge = [n for n in ("ge_submit_badge", "pad_stage") if n in fp]
    say(len(new_ge) == 2, "GE   new: ge_submit_badge (6.7 overlay request for the badge "
        "sub-rectangle), pad_stage (6.9 padded geometry)")


def check_pacer(front, verbose):
    print("== pacer: unchanged but for the lateness getter")
    pairs = (("src/sf2000_pacer.c", "sf2000_pacer.c"), ("include/sf2000_pacer.h", "sf2000_pacer.h"))
    for a, b in pairs:
        fa, fb = os.path.join(front, a), os.path.join(PLAYER, b)
        ta, tb = open(fa).read(), open(fb).read()
        rem, add = changes(ta, tb)
        ok, bad = multiset_ok(add, PACER_ALLOWED_ADD)
        say(not rem and ok, "%-22s -%d +%d lines (last_late_ns, sf2000_pacer_last_late_ns, "
            "copyright line)%s" % (b, len(rem), len(add), "" if ok and not rem else
                                   "  [unexpected: %r]" % (rem[:1] or bad)))
        if verbose:
            for l in difflib.unified_diff(ta.split("\n"), tb.split("\n"), a, b, lineterm="", n=0):
                print("     " + l)


def report_rest(fm, fp, verbose):
    print("== other functions (informational)")
    dev = set(GE) | set(ALSA)
    for n in sorted(set(fm) & set(fp) - dev):
        rem, add = changes(fm[n], fp[n])
        if rem or add:
            print("     changed  %-28s -%d +%d" % (n, len(rem), len(add)))
            if verbose:
                for l in difflib.unified_diff(fm[n].split("\n"), fp[n].split("\n"),
                                              "main.c:" + n, "player.c:" + n, lineterm="", n=1):
                    print("        " + l)
    print("     removed  " + " ".join(sorted(set(fm) - set(fp))))
    print("     added    " + " ".join(sorted(set(fp) - set(fm))))


def main():
    a = sys.argv[1:]
    verbose = "-v" in a
    a = [x for x in a if x != "-v"]
    front = a[0] if a else os.path.join(WORK, "frog2k-linux-frontend")
    main_src = open(os.path.join(front, "src/main.c")).read()
    player_src = open(os.path.join(PLAYER, "player.c")).read()
    fm, fp = funcs(main_src), funcs(player_src)
    head = "\n".join(player_src.split("\n")[:30])
    say(player_src.startswith("// SPDX-License-Identifier: MIT") and
        "Copyright (c) 2026 SF2000 Linux frontend contributors" in head and
        "Permission is hereby granted" in head,
        "player.c keeps SPDX MIT and the frontend's MIT copyright and permission notice")
    check_removals(main_src, player_src)
    check_device_code(fm, fp, verbose)
    check_pacer(front, verbose)
    report_rest(fm, fp, verbose)
    print("diffcheck: %s" % ("PASS" if not FAILS else "FAIL (%d)" % len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
