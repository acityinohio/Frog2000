# SPDX-License-Identifier: MIT
"""mkrom.py BIN GBA: raw linked image -> GBA ROM file.

Checks that the header has its fixed byte in place, sets the header
complement byte (0xBD) so the header checks out, and pads
the image to a multiple of 32 KiB with 0xFF (like an erased flash chip).
"""
import sys


def main():
    src, dst = sys.argv[1], sys.argv[2]
    rom = bytearray(open(src, 'rb').read())
    if len(rom) < 0xC0:
        sys.exit('mkrom.py: image shorter than a GBA header')
    if rom[0xB2] != 0x96:
        sys.exit('mkrom.py: no 0x96 at 0xB2: is the title 12 characters long?')
    rom[0xBD] = (-(sum(rom[0xA0:0xBD]) + 0x19)) & 0xFF
    pad = -len(rom) % 0x8000
    rom += b'\xff' * pad
    open(dst, 'wb').write(rom)


if __name__ == '__main__':
    main()
