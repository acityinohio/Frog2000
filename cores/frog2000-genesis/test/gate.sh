#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh [GAME...]: whole games in the core of the card, with buttons, beside the simple version (issue 40).
#
# The core as build.sh makes it, with its order in memory, and the simple one, both for the console's processor in qemu,
# and the simple one built for this computer: the three have to give the same bytes, every picture, sound, memory and a
# state.  The buttons are made up, always the same ones for a name.  Then, on this computer: with pictures that nobody
# sees, sound and memory stay as they are, and a game that goes on from its state is the same as one that never stopped.
#
# GAME: without one the free games of build/roms/genesis, sms and gg, and the cartridges with a battery that
# tools/pr-carts.py makes for the three machines.  PICTURES=N of each (600).  JOBS=N: so many games at once.  OUT=DIR:
# where it is built.  Needs the toolchain, and qemu ($QEMU, else the one of tools/pr-qemu.sh).  About a minute.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
G=${OUT:-$HERE/../../build/frog2000-genesis}/gate; mkdir -p "$G"		# common.sh has its own OUT
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -x "$QEMU" ] || { echo "WRONG: no qemu ($QEMU)"; exit 1; }
rm -rf "$G/out" "$G/carts"
core() { # NAME [VARIABLE=VALUE...]
	n=$1; shift
	env FROG2000="$FROG2000" FROG2000_OUT="$G/out" VARIANT="$n" NOBENCH=1 "$@" sh "$HERE/build.sh" > "$G/$n.log" 2>&1 ||
		{ tail -n 20 "$G/$n.log"; exit 1; }
}
core fast
core simple CPU=c Z80=c PICTURE=c SOUND=c
TWO="$FROG2000/tools/pr-run.c $FROG2000/lib/src/frog_coreopts.c"
I="-w -I$LRINC -I$FROG2000/lib/include" W="-Wl,--gc-sections,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
for n in fast simple; do
	o=$G/out/cores/genesis-$n.order; [ "$n" = fast ] || o=""
	# shellcheck disable=SC2046,SC2086
	"${X}gcc" $(core_flags O2) $I '-DPR_CORE="genesis"' -static -no-pie $W ${o:+-Wl,--section-ordering-file="$o"} \
		-o "$G/$n" $TWO "$G/out/cores/genesis-$n.a" -lm
done
s=""; for f in cart libretro machine pads sms vdp vdp4 picture picture4 fm psg sound; do s="$s $HERE/$f.c"; done
# shellcheck disable=SC2086
gcc -O2 $I '-DPR_CORE="genesis"' -I"$HERE" $W -o "$G/host" $TWO $s -lm
if [ $# = 0 ]; then
	python3 "$FROG2000/tools/pr-carts.py" "$G/carts" > /dev/null
	set -- "$G/carts/battery-sram.bin" "$G/carts/battery-sega.sms" "$G/carts/battery-sega.gg"
	for g in "$FROG2000"/build/roms/genesis/* "$FROG2000"/build/roms/sms/* "$FROG2000"/build/roms/gg/*; do
		[ ! -f "$g" ] || set -- "$@" "$g"
	done
	[ $# -gt 3 ] || { echo "WRONG: no free games (tools/fetch.sh --tests)"; exit 1; }
fi
cat > "$G/one.py" <<'P'
import os, random, struct, subprocess, sys, tempfile

def records(program, game, *options):
    """[(kind, a, bytes)] of tools/pr-run.c; the picture of a frame lies between two F"""
    r = subprocess.run(program + [game] + list(options), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out, at, d = [], 0, r.stdout
    while at + 16 <= len(d):
        _, kind, a, n = struct.unpack_from("<4I", d, at)
        out.append((chr(kind & 255), a, d[at + 16:at + 16 + n]))
        at += 16 + n
    if r.returncode or not out or out[-1][0] != "E":
        bad.append("stops with %d: %s" % (r.returncode, r.stderr.decode(errors="replace").strip()[-200:]))
        return []
    return out

def frames(all_, kinds, first=0):
    out, n = [], -1
    for k, a, b in all_:
        if k == "F":
            n = a
        elif k in kinds and n >= first:
            out.append((n, k, a, b))
    return out

game, bad = sys.argv[1], []
where, n = os.environ["G"], int(os.environ["PICTURES"])
name = os.path.basename(game)
chance = random.Random(name)
qemu = ["setarch", "-R", os.environ["QEMU"], "-cpu", "24Kc"]
with tempfile.TemporaryDirectory() as t:
    with open(t + "/buttons", "w") as f:
        at = 30
        while at < n:                           # now and then Start, else a direction and some of the eight buttons
            f.write("%d %x\n" % (at, 8 if chance.random() < .2 else chance.choice((0, 16, 32, 64, 128, 144)) | chance.getrandbits(12) & 0xf03))
            at += chance.randint(2, 40)
    o = ["--frames=%d" % n, "--script=%s/buttons" % t]
    half = n // 2
    right = records([where + "/host"], game, *o, "--save=%d" % half)
    for p in "simple", "fast":
        if records(qemu + [where + "/" + p], game, *o, "--save=%d" % half) != right:
            bad.append("another picture, sound, memory or state: the %s core on the console's processor" % p)
    hidden = records([where + "/host"], game, *o, "--skip=aaaaaaaa")
    if frames(hidden, "AM") != frames(right, "AM"):
        bad.append("another sound or memory with pictures that nobody sees")
    state = [b for k, _, b in right if k == "S"]
    if len(state) != 1:
        bad.append("no state")
    else:
        with open(t + "/state", "wb") as f:
            f.write(state[0])
        with open(t + "/buttons") as f:
            rows = [x.split() for x in f]
        held = [m for a, m in rows if int(a) < half][-1:]
        with open(t + "/rest", "w") as f:
            f.write("".join("0 %s\n" % m for m in held) + "".join("%d %s\n" % (int(a) - half, m) for a, m in rows if int(a) >= half))
        rest = records([where + "/host"], game, "--frames=%d" % (n - half), "--script=%s/rest" % t, "--load=%s/state" % t)
        if [x[1:] for x in frames(rest, "VA")] != [x[1:] for x in frames(right, "VA", half)]:
            bad.append("goes on in another way from its state")
    shown = {b for k, _, b in right if k == "V"}
    loud = any(x for k, _, b in right if k == "A" for x in set(b))
print("%s %s: %d pictures, %d different ones%s" % ("WRONG" if bad else "ok   ", name, n, len(shown), "" if loud else ", no sound"))
for b in bad:
    print("  WRONG: " + b)
sys.exit(bool(bad))
P
export G QEMU PICTURES="${PICTURES:-600}"
printf '%s\0' "$@" | xargs -0 -n 1 -P "${JOBS:-$(nproc)}" nice python3 "$G/one.py" || { echo "SOMETHING IS WRONG"; exit 1; }
echo "$# games: all the same"
