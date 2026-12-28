#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sheet.py PAK OUT.png [N] [START]: a contact sheet of N images of a
FROGPAK1 pack, decoded with the reference decoder of artpack.py and
centred in 144x192 slots on the launcher background, as the launcher
shows them (for review of the scaling and the palette)."""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import artpack  # noqa: E402
from PIL import Image  # noqa: E402


def main():
    pak, out = sys.argv[1], sys.argv[2]
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 24
    start = int(sys.argv[4]) if len(sys.argv) > 4 else 0
    with open(pak, "rb") as f:
        data = f.read()
    assert data[:8] == artpack.PAK_MAGIC
    nimg, = struct.unpack_from("<I", data, 20)
    off_img, = struct.unpack_from("<I", data, 32)
    cols = 8
    picks = list(range(start, min(nimg, start + n)))
    rows = (len(picks) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * 148, rows * 196), (0, 0, 0))
    for k, i in enumerate(picks):
        off, ln, _c = struct.unpack_from("<III", data, off_img + 12 * i)
        w, h, px = artpack.decode_blob(data[off:off + ln])
        slot = Image.new("RGB", (artpack.SLOT_W, artpack.SLOT_H), artpack.BG)
        rgb = bytearray()
        for v in px:
            r, g, b = v >> 11, (v >> 5) & 63, v & 31
            rgb += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))
        slot.paste(Image.frombytes("RGB", (w, h), bytes(rgb)),
                   ((artpack.SLOT_W - w) // 2, (artpack.SLOT_H - h) // 2))
        sheet.paste(slot, ((k % cols) * 148 + 2, (k // cols) * 196 + 2))
    sheet.save(out)
    print("sheet:", out, len(picks), "images")


if __name__ == "__main__":
    main()
