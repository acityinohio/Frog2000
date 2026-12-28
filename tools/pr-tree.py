#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pr-tree.py [DIR]: may every file of the repository be there?

The first of the automatic checks (.github/workflows/check.yml).  It looks at
the files git knows in DIR (default: this repository), or at all files when
DIR is no git checkout, and refuses

  - games, save states, saves, BIOS files, firmware, programs, archives;
  - every other binary file, but the screenshots in docs/images;
  - text files over 300 KB, but the ones listed in BIG;
  - kinds of files that are not listed in KINDS or NAMES;
  - symbolic links, submodules, odd names, names that differ only in case;
  - long blocks of encoded data in a text file.

If a new kind of file is right, add it to the lists here.  That is a change
the owner looks at (docs/maintaining.md).  Exit 0: all right, 1: not.
"""
import os
import re
import struct
import subprocess
import sys
import zlib

KB = 1024
LIMIT = 300 * KB

# text files by their ending
KINDS = set("""
    .py .sh .c .h .S .cpp .inc .ld .def .patch .md .txt .yml .fragment .list
    .log .ref .order .pins .off .tsv .bdf .fbench .sha256
""".split())
# files without an ending, and dot files
NAMES = {"LICENSE", "README", "SHA256SUMS", "copyright", ".gitignore"}
# larger text files: path, most bytes
BIG = {
    "cores/snes9x2005/patches/0002-gsu-generated.patch": 900 * KB,
    "cores/snes9x2005/patches/0004-cpu-gen.patch": 1000 * KB,
}
# binary files: path, how they begin, most bytes
BINARY = [
    (r"docs/images/[a-z0-9-]+\.png", b"\x89PNG\r\n\x1a\n", 200 * KB),
]
# only for a better message: what somebody may want to add
GAMES = set("""
    .nes .fds .sfc .smc .gb .gbc .gba .bin .gen .smd .32x .sms .gg .pce .sgx
    .iso .cue .chd .pbp .cso .rom .a26 .ws .wsc .ngp .ngc .n64 .z64 .v64 .nds
""".split())
STATES = set(".sav .srm .state .sta .st0 .pic .slt .rtc .eep .fla".split())
FIRMWARE = set(".asd .bios .dtb .img .uimage .fw .hex".split())
PROGRAMS = set(".o .a .so .elf .exe .dll .ko .pyc .debug .class .wasm".split())
ARCHIVES = set(".zip .7z .rar .gz .tgz .xz .bz2 .zst .tar .lz4 .pak .db .cpio".split())

CODED = re.compile(rb"^[ \t\"'+,]*(?:0x)?[A-Za-z0-9+/=]{60,}[\"',\\ \t]*$")
CODED_LINES = 30


def png_ok(b):
    """A PNG with its parts whole and nothing behind its end."""
    at, first = 8, True
    while at + 12 <= len(b):
        n, kind = struct.unpack(">I4s", b[at:at + 8])
        end = at + 12 + n
        if end > len(b) or zlib.crc32(b[at + 4:end - 4]) != struct.unpack(">I", b[end - 4:end])[0]:
            return False
        if first and kind != b"IHDR":
            return False
        if kind not in (b"IHDR", b"PLTE", b"IDAT", b"IEND", b"tRNS", b"gAMA", b"sRGB", b"pHYs", b"cHRM", b"sBIT"):
            return False
        if kind == b"IEND":
            return end == len(b)
        at, first = end, False
    return False


def look(path, mode, data):
    """What is wrong with one file: a list of sentences."""
    if mode == "120000":
        return ["is a symbolic link"]
    if mode == "160000":
        return ["is a submodule"]
    if mode not in ("100644", "100755"):
        return ["has the mode %s" % mode]
    if not re.fullmatch(r"[A-Za-z0-9_.+/-]+", path) or ".." in path.split("/") or "/-" in "/" + path:
        return ["has a name with other characters than letters, digits and _ . + -"]
    name = os.path.basename(path)
    end = os.path.splitext(name)[1]
    low = end.lower()
    for kinds, what in ((GAMES, "a game"), (STATES, "a save or a save state"), (FIRMWARE, "firmware"),
                        (PROGRAMS, "a built program"), (ARCHIVES, "an archive")):
        if low in kinds:
            return ["looks like %s" % what]
    for rx, magic, most in BINARY:
        if re.fullmatch(rx, path):
            if not data.startswith(magic):
                return ["is not what its name says"]
            if len(data) > most:
                return ["has %d bytes, at most %d are allowed" % (len(data), most)]
            if magic[1:4] == b"PNG" and not png_ok(data):
                return ["is a PNG file with something else in it, or damaged"]
            return []
    if end not in KINDS and name not in NAMES:
        return ["is of a kind that is not in the lists of tools/pr-tree.py"]
    bad = []
    if re.search(rb"[\0-\x08\x0e-\x1f\x7f]", data):
        bad.append("is a binary file")
    most = BIG.get(path, LIMIT)
    if len(data) > most:
        bad.append("has %d bytes, at most %d are allowed" % (len(data), most))
    run = 0
    for i, line in enumerate(data.split(b"\n"), 1):
        run = run + 1 if CODED.match(line.rstrip(b"\r")) else 0
        if run == CODED_LINES:
            bad.append("has a long block of encoded data that ends after line %d" % i)
            break
    return bad


def files(top):
    """(path, mode, data) of every file."""
    r = subprocess.run(["git", "-C", top, "ls-files", "-s", "-z"], capture_output=True)
    if r.returncode == 0 and r.stdout:
        for e in r.stdout.decode("utf-8", "backslashreplace").split("\0"):
            if e:
                info, path = e.split("\t", 1)
                mode = info.split()[0]
                full = os.path.join(top, path)
                data = b""
                if mode in ("100644", "100755") and os.path.isfile(full) and not os.path.islink(full):
                    with open(full, "rb") as f:
                        data = f.read()
                yield path, mode, data
        return
    for d, ds, fs in os.walk(top):
        if d == top:
            ds[:] = [x for x in ds if x not in (".git", "build")]
        ds[:] = [x for x in ds if x != "__pycache__"]
        for f in fs:
            full = os.path.join(d, f)
            if os.path.islink(full):
                yield os.path.relpath(full, top), "120000", b""
                continue
            with open(full, "rb") as h:
                yield os.path.relpath(full, top), "100755" if os.access(full, os.X_OK) else "100644", h.read()


def check(entries):
    bad, seen, n = [], {}, 0
    for path, mode, data in sorted(entries):
        n += 1
        bad += [(path, what) for what in look(path, mode, data)]
        other = seen.setdefault(path.lower(), path)
        if other != path:
            bad.append((path, "differs from %s only in upper and lower case" % other))
    return n, bad


def main():
    top = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    n, bad = check(files(top))
    for path, what in bad:
        print("BAD  %s %s" % (ascii(path)[1:-1], what))
    print("pr-tree.py: %s, %d files, %d problems" % ("FAIL" if bad or not n else "PASS", n, len(bad)))
    return 1 if bad or not n else 0


if __name__ == "__main__":
    sys.exit(main())
