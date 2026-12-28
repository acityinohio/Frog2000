#!/bin/bash
# SPDX-License-Identifier: MIT
# padlink.sh ORDER OUTDIR: the player with the present core and this order file, at the cache places of the reference (padlink.py)
. "$(dirname "$0")/env.sh"; mkdir -p "$2"; exec python3 -I "$FD/padlink.py" "$1" "$2"
