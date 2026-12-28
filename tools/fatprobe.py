#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""fatprobe.py: count the raw 32-byte directory entries of a FAT32 directory
in an image, for the SF2000 bootloader's bios/ quirk.

The stock bootloader locks up when the bios folder's directory holds 4n or
4n+1 entries (docs/hardware.md, "Start").  The count used here is
every slot before the end-of-directory marker: ".", "..", long-name (LFN)
slots, short-name slots and deleted slots.  Counting the dot entries is the
reading consistent with stock cards booting: a stock bios/ holding only
bisrv.asd written without an LFN has 3 slots (safe); without the dots it
would be 1 (= 4n+1) and every stock card would lock up.

Usage: fatprobe.py IMG[@@OFFSET] /DIR [/DIR...]
  OFFSET defaults to the first MBR partition when sector 0 is an MBR,
  else 0 (whole-device FAT).  Prints one line per directory:
  /bios slots=3 used=3 lfn=0 deleted=0 safe=yes names=., .., BISRV.ASD
Exit status 0 when every directory is safe, 1 otherwise, 2 on errors.
"""
import struct
import sys


def image_offset(path):
    with open(path, "rb") as f:
        s0 = f.read(512)
    if len(s0) < 512 or s0[510:512] != b"\x55\xaa":
        return 0
    if s0[82:90] == b"FAT32   " or s0[54:59] in (b"FAT12", b"FAT16"):
        return 0
    lba = struct.unpack_from("<I", s0, 446 + 8)[0]
    return lba * 512


class Fat32:
    def __init__(self, path, offset=None):
        self.f = open(path, "rb")
        self.off = image_offset(path) if offset is None else offset
        bs = self.read(0, 512)
        self.bps = struct.unpack_from("<H", bs, 11)[0]
        self.spc = bs[13]
        rsvd = struct.unpack_from("<H", bs, 14)[0]
        nfats = bs[16]
        fatsz = struct.unpack_from("<I", bs, 36)[0]
        self.root = struct.unpack_from("<I", bs, 44)[0]
        if bs[82:90] != b"FAT32   " or self.bps not in (512, 1024, 2048, 4096):
            raise ValueError("not a FAT32 volume at offset %d" % self.off)
        self.fat_start = rsvd * self.bps
        self.data_start = (rsvd + nfats * fatsz) * self.bps
        self.csize = self.spc * self.bps

    def read(self, pos, n):
        self.f.seek(self.off + pos)
        return self.f.read(n)

    def chain(self, clus):
        seen = set()
        while 2 <= clus < 0x0FFFFFF8 and clus not in seen:
            seen.add(clus)
            yield clus
            clus = struct.unpack("<I", self.read(self.fat_start + 4 * clus, 4))[0] & 0x0FFFFFFF

    def dir_slots(self, clus):
        """Raw 32-byte slots up to (not including) the end marker."""
        for c in self.chain(clus):
            data = self.read(self.data_start + (c - 2) * self.csize, self.csize)
            for i in range(0, len(data), 32):
                e = data[i:i + 32]
                if e[0] == 0:
                    return
                yield e

    def entries(self, clus):
        """(slot list, [(display name, short name, attr, first cluster)])."""
        slots = list(self.dir_slots(clus))
        out, lfn = [], []
        for e in slots:
            if e[0] == 0xE5:
                lfn = []
                continue
            attr = e[11]
            if attr == 0x0F:
                part = e[1:11] + e[14:26] + e[28:32]
                lfn.insert(0, part.decode("utf-16-le", "replace").split("\0")[0].replace("￿", ""))
                continue
            base = e[0:8].decode("latin-1").rstrip()
            ext = e[8:11].decode("latin-1").rstrip()
            short = base + ("." + ext if ext else "")
            # Windows NT case bits (byte 12): lower-case base / extension
            # stored without an LFN slot.
            shown = (base.lower() if e[12] & 0x08 else base) + \
                ("." + (ext.lower() if e[12] & 0x10 else ext) if ext else "")
            first = (struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0]
            out.append(("".join(lfn) or shown, short, attr, first))
            lfn = []
        return slots, out

    def lookup(self, path):
        clus = self.root
        for comp in [p for p in path.split("/") if p]:
            _, ents = self.entries(clus)
            for name, short, attr, first in ents:
                if attr & 0x10 and comp.upper() in (name.upper(), short.upper()):
                    clus = first
                    break
            else:
                raise FileNotFoundError(path)
        return clus

    def probe(self, path):
        clus = self.lookup(path)
        slots, ents = self.entries(clus)
        used = sum(1 for e in slots if e[0] != 0xE5)
        lfn = sum(1 for e in slots if e[0] != 0xE5 and e[11] == 0x0F)
        deleted = sum(1 for e in slots if e[0] == 0xE5)
        n = len(slots)
        return {"dir": path, "slots": n, "used": used, "lfn": lfn, "deleted": deleted,
                "safe": n % 4 not in (0, 1), "names": [x[0] for x in ents]}


def quirk_safe(n):
    return n % 4 not in (0, 1)


def main(argv):
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    spec = argv[1]
    off = None
    if "@@" in spec:
        spec, o = spec.split("@@", 1)
        off = int(o)
    try:
        fs = Fat32(spec, off)
    except (OSError, ValueError) as e:
        print("fatprobe: %s" % e, file=sys.stderr)
        return 2
    rc = 0
    for d in argv[2:]:
        try:
            r = fs.probe(d)
        except FileNotFoundError:
            print("%s missing" % d)
            rc = max(rc, 2)
            continue
        print("%s slots=%d used=%d lfn=%d deleted=%d safe=%s names=%s" % (
            r["dir"], r["slots"], r["used"], r["lfn"], r["deleted"],
            "yes" if r["safe"] else "NO", ", ".join(r["names"])))
        if not r["safe"]:
            rc = max(rc, 1)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
