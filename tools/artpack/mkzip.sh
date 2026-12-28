#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/artpack/mkzip.sh: check the built title databases and art
# packs ($OUT/artpack, from build.sh) and package the optional art pack.
#
#   mkzip.sh [--check-only] [--zip FILE]
#
# Check (always): titles/<sys>.db and art/<sys>.pak for all nine systems
# (gb gbc gba nes snes genesis sms gg pce), each with the right magic, system number,
# file size / header CRC / body or index CRC, the 144x192 slot, the pack's
# build id equal to its database's, and every image's CRC-32; the licence
# text and attribution in licenses/.
# Zip (unless --check-only): Frog2000-artpack.zip (default $OUT/Frog2000-
# artpack.zip), stored (the packs are already compressed), fixed
# timestamps, sorted:
#   README-artpack.txt                  (tools/artpack/README-artpack.txt)
#   system/art/<sys>.pak
#   system/licenses/CC-BY-SA-4.0.txt, titles-and-art-ATTRIBUTION.txt
# and next to it <zip>.manifest.txt (size and sha256 per file) and
# <zip>.sha256 (Frog2000-artpack.zip.manifest.txt, Frog2000-artpack.zip.sha256).  The art itself is third-party (libretro-thumbnails) and is
# never put into the repository: only this script and the builder are.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
A=${ARTPACK_DIR:-$OUT/artpack}
Z=$OUT/Frog2000-artpack.zip
CHECK_ONLY=0
while [ $# -gt 0 ]; do
	case $1 in
	--check-only) CHECK_ONLY=1; shift ;;
	--zip) Z=$2; shift 2 ;;
	*) echo "mkzip: unknown argument $1" >&2; exit 2 ;;
	esac
done

# ---- check -------------------------------------------------------------------
python3 -I - "$A" <<'PY'
import os, struct, sys, zlib
A = sys.argv[1]
SYS = ["gb", "gbc", "gba", "nes", "snes", "genesis", "sms", "gg", "pce"]   # frog_sys_t order
bad = []
def need(c, msg):
    if not c:
        bad.append(msg)
    return c
for no, s in enumerate(SYS):
    db_p, pak_p = os.path.join(A, "titles", s + ".db"), os.path.join(A, "art", s + ".pak")
    if not need(os.path.isfile(db_p), "missing " + db_p) or not need(os.path.isfile(pak_p), "missing " + pak_p):
        continue
    d = open(db_p, "rb").read()
    h = d[:64]
    if not need(len(d) >= 64 and h[:8] == b"FROGTDB1", s + ".db: not a FROGTDB1 file"):
        continue
    ver, sysno, bid, nn, nc, nk, _oc, _ok, _on, _os, _sl, fs, bc, hc = struct.unpack_from("<14I", h, 8)
    need(ver == 1 and sysno == no, "%s.db: version %d system %d" % (s, ver, sysno))
    need(fs == len(d), "%s.db: size %d, header says %d" % (s, len(d), fs))
    need(zlib.crc32(h[:60]) == hc and zlib.crc32(d[64:]) == bc, s + ".db: CRC mismatch")
    p = open(pak_p, "rb").read()
    h = p[:64]
    if not need(len(p) >= 64 and h[:8] == b"FROGPAK1", s + ".pak: not a FROGPAK1 file"):
        continue
    ver, sysno = struct.unpack_from("<II", h, 8)
    sw, sh = struct.unpack_from("<HH", h, 16)
    ni, npn, npc, oi, _onm, oc, bid2 = struct.unpack_from("<7I", h, 20)
    ic, phc = struct.unpack_from("<II", h, 56)
    need(ver == 1 and sysno == no and (sw, sh) == (144, 192), "%s.pak: version/system/slot" % s)
    need(bid2 == bid, "%s.pak: build id %08x, database %08x" % (s, bid2, bid))
    need(zlib.crc32(h[:60]) == phc, s + ".pak: header CRC")
    imgs = [struct.unpack_from("<III", p, oi + 12 * i) for i in range(ni)]
    first = min([o for o, _l, _c in imgs] or [oc + 8 * npc])
    need(zlib.crc32(p[oi:first]) == ic, s + ".pak: index CRC")
    nbad = sum(1 for o, l, c in imgs if o + l > len(p) or l > 65536 or zlib.crc32(p[o:o + l]) != c)
    need(nbad == 0, "%s.pak: %d damaged images" % (s, nbad))
    print("artpack check %-8s db %7d B %5d names %5d crcs | pak %9d B %5d images %5d names %5d crcs"
          % (s, len(d), nn, nc, len(p), ni, npn, npc))
for f in ("CC-BY-SA-4.0.txt", "titles-and-art-ATTRIBUTION.txt"):
    need(os.path.isfile(os.path.join(A, "licenses", f)), "missing licenses/" + f)
if bad:
    sys.exit("artpack check FAILED:\n  " + "\n  ".join(bad))
print("artpack check ok: %d databases and packs, licences" % len(SYS))
PY
[ "$CHECK_ONLY" = 1 ] && exit 0

# ---- zip -----------------------------------------------------------------------
[ -f "$HERE/README-artpack.txt" ] || { echo "mkzip: no $HERE/README-artpack.txt" >&2; exit 1; }
python3 -I - "$A" "$HERE/README-artpack.txt" "$Z" <<'PY'
import hashlib, os, sys, time, zipfile
A, readme, out = sys.argv[1:4]
SYS = ["gb", "gbc", "gba", "nes", "snes", "genesis", "sms", "gg", "pce"]
files = [("README-artpack.txt", readme)]
files += [("system/art/%s.pak" % s, os.path.join(A, "art", s + ".pak")) for s in SYS]
files += [("system/licenses/" + f, os.path.join(A, "licenses", f))
          for f in ("CC-BY-SA-4.0.txt", "titles-and-art-ATTRIBUTION.txt")]
files.sort()
dt = time.gmtime(int(os.environ.get("SOURCE_DATE_EPOCH", "1767225600")))[:6]   # 2026-01-01
dirs = sorted({n.rsplit("/", i)[0] + "/" for n, _ in files for i in (1, 2) if n.count("/") >= i})
tmp = out + ".tmp"
with zipfile.ZipFile(tmp, "w", zipfile.ZIP_STORED) as z:
    for d in dirs:
        zi = zipfile.ZipInfo(d, dt)
        zi.create_system = 3
        zi.external_attr = (0o40755 << 16) | 0x10
        z.writestr(zi, b"")
    for name, path in files:
        zi = zipfile.ZipInfo(name, dt)
        zi.create_system = 3
        zi.external_attr = (0o100644) << 16
        zi.compress_type = zipfile.ZIP_DEFLATED if name.endswith(".txt") else zipfile.ZIP_STORED
        with open(path, "rb") as f:
            z.writestr(zi, f.read())
with zipfile.ZipFile(tmp) as z:
    if z.testzip():
        sys.exit("zip test failed")
    got = sorted(n for n in z.namelist() if not n.endswith("/"))
if got != [n for n, _ in files]:
    sys.exit("zip listing differs")
os.replace(tmp, out)
with open(out + ".manifest.txt", "w") as m:
    m.write("Frog2000 art pack (optional; unzip onto the root of a Frog2000 card)\n")
    m.write("files (bytes, sha256, path):\n")
    for name, path in files:
        h = hashlib.sha256(open(path, "rb").read()).hexdigest()
        m.write("  %10d  %s  %s\n" % (os.path.getsize(path), h, name))
print("mkzip: %s: %d files, %d bytes" % (out, len(files), os.path.getsize(out)))
PY
(cd "$(dirname "$Z")" && sha256sum "$(basename "$Z")") > "$Z.sha256"
cat "$Z.sha256"
