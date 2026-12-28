#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bundlecheck.py [--dev] ZIP|TREE [--artpack ZIP]: what an update may put on a card.

The card already holds its owner's games, saves, save states, box art, name
cache, settings, results and logs.  An update unzipped over it replaces files
of the same name, so the bundle may hold Frog2000's own files only: this is the
list of them, and everything else is refused (a new file needs a line here).
The bench folder is for development cards (--dev).
Also refused: folder entries and empty folders (Finder's "Replace" would
delete what the card has there), names that differ only in letter case, and with
--artpack a file that is in the art pack too, unless it is byte for byte the
same.
Prints "bundlecheck: ok ..." and exits 0, or one line per fault and exits 1."""
import os
import re
import sys
import zipfile

OWN = re.compile(r"""README-Frog2000\.txt
|bios/BISRV\.ASD
|system/(MANIFEST|SHA256SUMS)\.txt
|system/frog2000-boot\.log
|system/cores/frog2000-\w+
|system/fallback/BISRV\.ASD
|system/licenses/[\w.-]+\.txt
|system/titles/(gb|gbc|gba|nes|snes|genesis|sms|gg|pce)\.db""", re.X | re.I)


BENCH = re.compile(r"bench/([\w-]+\.fbench|README-bench\.txt|bin/frogbench-[\w-]+)", re.I)


def read(path):
    """{name: content}, folders with nothing in them as {"name/": b""}."""
    if not os.path.isdir(path):
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            if len(names) != len(set(names)):
                sys.exit("bundlecheck: a name is twice in the zip")
            return {n: z.read(n) for n in names}
    out = {}
    for d, dirs, files in os.walk(path):
        rel = os.path.relpath(d, path)
        rel = "" if rel == "." else rel.replace(os.sep, "/") + "/"
        if rel and not dirs and not files:
            out[rel] = b""
        for f in files:
            with open(os.path.join(d, f), "rb") as h:
                out[rel + f] = h.read()
    return out


def check(files, art=None, dev=False):
    bad = [n + ": " + ("a folder entry" if n.endswith("/") else "not one of Frog2000's own files")
           for n in files if not (OWN.fullmatch(n) or dev and BENCH.fullmatch(n))]
    low = {}
    for n in files:
        for i in range(1, n.count("/") + 2):
            p = "/".join(n.split("/")[:i])
            if low.setdefault(p.lower(), p) != p:
                bad.append("%s and %s are one name on the card" % (p, low[p.lower()]))
    for n in art or {}:
        if n in files and not n.endswith("/") and files[n] != art[n]:
            bad.append("%s: another content than in the art pack" % n)
    return bad


def main():
    a = sys.argv[1:]
    art = read(a.pop(a.index("--artpack") + 1)) if "--artpack" in a else None
    dev = "--dev" in a
    a = [x for x in a if x not in ("--artpack", "--dev")]
    if len(a) != 1:
        sys.exit(__doc__)
    files = read(a[0])
    bad = check(files, art, dev)
    for b in bad:
        print("bundlecheck: " + b)
    if not bad:
        print("bundlecheck: ok, %d files, all Frog2000's own" % len(files))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
