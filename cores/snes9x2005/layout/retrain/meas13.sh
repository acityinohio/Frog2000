#!/bin/bash
# SPDX-License-Identifier: MIT
# meas13.sh TAG...: run.sh on bin/TAG (real.sh or player.sh made it), all 13 workloads; mtab.py TAG REFTAG prints the table
. "$(dirname "$0")/env.sh"
for T in "$@"; do for k in $KEYS13; do F2=600; case $k in homebrew*) F2=480;; esac; FR=$F2 bash "$D/run.sh" $k $T "$RT/bin/$T/fbq" "$RT/bin/$T/dev"; done; done
