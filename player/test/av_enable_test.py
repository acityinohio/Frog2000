#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# player/test/av_enable_test.py (added by the verifier): render-skip
# must reach the core.  run.py's t_skip checks the player's own av_skip flag
# (the frame log's av=2) and that skipped frames are not presented, but not
# what RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE returned to the core: a
# player that always answers 3 passes t_skip.  The cores that honour the
# query (QuickNES, PicoDrive, frog2000-snes, Beetle PCE Fast) make no video
# callback on a frame they were told to skip, so vcalls=0 on every av=2 frame
# proves the core saw the skip.  Gambatte and gpSP call video on every frame either way, so they
# are not checked.
#
#   python3 av_enable_test.py [--player PATH --core CORE] [--results DIR]
# Exit 0 when every check passes.
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run as R  # noqa: E402

HONOURS = ("quicknes", "picodrive", "snes", "pce_fast")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--core", action="append")
    ap.add_argument("--player")
    ap.add_argument("--results", default=R.PD + "/test/results-av")
    a = ap.parse_args()
    R.RES = a.results
    R.QUIET = True
    if a.player:
        R.PLAYER_OVERRIDE = a.player
    failed = 0
    for core in a.core or HONOURS:
        r = R.run_player(core, "av-enable", ppm="", stop=200,
                         env={"FROG_HOST_LATE": "100-111:25000"})
        sk = [fr for fr in r.frames if fr["av"] == 2]
        drawn = [fr["f"] for fr in sk if fr["vcalls"]]
        ok = r.rc == 0 and sk and not drawn
        failed += not ok
        print("%s %-12s render-skip reaches the core: %d skipped frames, video "
              "callbacks on %s" % ("ok  " if ok else "FAIL", core, len(sk), drawn or "none"))
    print("av_enable_test: %d failed" % failed)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
