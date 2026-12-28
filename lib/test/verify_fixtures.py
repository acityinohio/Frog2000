# SPDX-License-Identifier: MIT
"""verify_fixtures.py FIXDIR SD: adversarial fixtures for verify_adv.c.

Writes zips (several files, macOS junk, data descriptors, fake EOCD in the
comment, ZIP64 marker), images (huge, odd, tall/wide, progressive JPEG,
grey+alpha, palette, 16-bit, truncated, decompression-bomb header) and an SD
tree with common folder names, mixed-case roots, macOS junk, an empty
system folder and a 1000-entry folder.
"""
import io
import os
import struct
import sys
import zipfile
import zlib

from PIL import Image

fix, sd = sys.argv[1], sys.argv[2]
os.makedirs(fix, exist_ok=True)


def w(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


rom = bytes((i * 7 + 3) & 0xFF for i in range(70000))
w(os.path.join(fix, "rom.bin"), rom)

# zip with several entries: junk first, then the wanted one, then another
with zipfile.ZipFile(os.path.join(fix, "multi.zip"), "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("readme.txt", b"hello")
    z.writestr("__MACOSX/._game.gba", b"junk-resource-fork")
    z.writestr("._game.gba", b"junk2")
    z.writestr("sub/._x.gba", b"junk3")
    z.writestr("__macosx/game.gba", b"junk4")
    z.writestr("dir/", b"")
    z.writestr("Game Name (USA).GBA", rom)
    z.writestr("second.gba", b"second")

# data descriptor (bit 3): written to a non-seekable stream
class NoSeek(io.RawIOBase):
    def __init__(self):
        self.buf = bytearray()

    def writable(self):
        return True

    def write(self, b):
        self.buf += b
        return len(b)


ns = NoSeek()
with zipfile.ZipFile(ns, "w", zipfile.ZIP_DEFLATED) as z:
    with z.open("dd.nes", "w") as f:
        f.write(rom)
w(os.path.join(fix, "datadesc.zip"), bytes(ns.buf))

# stored entry
with zipfile.ZipFile(os.path.join(fix, "stored.zip"), "w", zipfile.ZIP_STORED) as z:
    z.writestr("s.sfc", rom)

# a comment that contains a fake EOCD record (signature + plausible fields)
fake = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, 1, 1, 46, 0, 0)
with zipfile.ZipFile(os.path.join(fix, "fakeeocd.zip"), "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("f.gb", rom)
    z.comment = b"comment " + fake

# ZIP64 forced
with zipfile.ZipFile(os.path.join(fix, "zip64.zip"), "w", zipfile.ZIP_DEFLATED,
                     allowZip64=True) as z:
    with z.open("z.gb", "w", force_zip64=True) as f:
        f.write(rom)

# empty zip, zip with only junk
with zipfile.ZipFile(os.path.join(fix, "empty.zip"), "w") as z:
    pass
with zipfile.ZipFile(os.path.join(fix, "junkonly.zip"), "w") as z:
    z.writestr("__MACOSX/._a.gb", b"x")
    z.writestr("._a.gb", b"y")
# entry name of length 1 at the very end of the central directory
with zipfile.ZipFile(os.path.join(fix, "short.zip"), "w") as z:
    z.writestr(".", b"x")

# ---- images
def save(img, name, **kw):
    img.save(os.path.join(fix, name), **kw)


save(Image.new("RGB", (1, 1), (255, 0, 0)), "one.png")
save(Image.new("RGB", (1, 4096), (0, 255, 0)), "tall1x4096.png")
save(Image.new("RGB", (4096, 1), (0, 0, 255)), "wide4096x1.png")
save(Image.new("RGB", (4097, 1), (0, 0, 255)), "wide4097x1.png")
save(Image.new("RGB", (1024, 1024), (10, 20, 30)), "mpx1024.png")
save(Image.new("RGB", (1025, 1024), (10, 20, 30)), "mpx1025.png")
save(Image.new("RGB", (1200, 1600), (200, 100, 50)), "boxart1200x1600.jpg", quality=80)
save(Image.new("RGB", (600, 800), (200, 100, 50)), "prog.jpg", quality=80, progressive=True)
save(Image.new("LA", (50, 70), (128, 128)), "greyalpha.png")
save(Image.new("P", (33, 17)), "palette.png")
save(Image.new("I;16", (40, 30)), "sixteen.png")
save(Image.new("RGBA", (145, 193), (0, 0, 0, 0)), "transparent.png")
with open(os.path.join(fix, "mpx1024.png"), "rb") as f:
    png = f.read()
w(os.path.join(fix, "trunc.png"), png[: len(png) // 2])
w(os.path.join(fix, "empty.png"), b"")
w(os.path.join(fix, "notimage.png"), b"this is not an image at all" * 10)
# decompression bomb header: 4000x4000 IHDR, tiny IDAT
def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)


bomb = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 4000, 4000, 8, 2, 0, 0, 0)) \
    + chunk(b"IDAT", zlib.compress(b"\0" * 1000)) + chunk(b"IEND", b"")
w(os.path.join(fix, "bomb.png"), bomb)
# PNG claiming 1000x1000 with corrupt IDAT
bad = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1000, 1000, 8, 2, 0, 0, 0)) \
    + chunk(b"IDAT", b"\x78\x9c" + os.urandom(3000)) + chunk(b"IEND", b"")
w(os.path.join(fix, "badidat.png"), bad)

# ---- SD tree
names = ["SNES", "Gameboy Advance", "Sega Genesis", "NES", "Gameboy", "Gameboy Color"]
for n in names:
    os.makedirs(os.path.join(sd, "rom", n), exist_ok=True)
os.makedirs(os.path.join(sd, "ROMS", "gba"), exist_ok=True)
os.makedirs(os.path.join(sd, "ROMS", "GAME_BOY_ADVANCE"), exist_ok=True)
os.makedirs(os.path.join(sd, "rom", "__MACOSX"), exist_ok=True)
os.makedirs(os.path.join(sd, "rom", "._SNES"), exist_ok=True)
w(os.path.join(sd, "rom", "megadrive"), b"a file, not a folder")
# art, mixed case
gba = os.path.join(sd, "rom", "Gameboy Advance")
w(os.path.join(gba, "Tony Hawk's \"Pro\" Skater 2.gba"), b"x")
Image.new("RGB", (100, 140), (1, 2, 3)).save(os.path.join(gba, "art_tmp.png"))
os.makedirs(os.path.join(gba, "ART"), exist_ok=True)
os.replace(os.path.join(gba, "art_tmp.png"), os.path.join(gba, "ART", "TONY HAWK'S \"PRO\" SKATER 2.PNG"))
os.makedirs(os.path.join(gba, "ART", "dir.png"), exist_ok=True)  # a directory named like art
Image.new("RGB", (10, 10)).save(os.path.join(gba, "ART", "jpegkey.jpeg"), format="JPEG")
# 1000-entry folder
nes = os.path.join(sd, "rom", "NES")
for i in range(1000):
    w(os.path.join(nes, "Game %d (USA).nes" % i), b"")
print("fixtures ok")
