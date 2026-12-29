#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Packs data for the SPC7110, a chip in Super NES cartridges that unpacks tiles while the game runs.

  spc7110_pack.py MODE IN OUT         pack the file IN; MODE is 0, 1 or 2 (1, 2 or 4 bits a pixel)
  spc7110_pack.py --check [EXAMPLES]  pack and unpack a lot of made-up data, and the examples of a file if one is given

From Python: pack(data, mode) and unpack(packed, mode, length).

Source: Fullsnes, "SNES Cart SPC7110 Decompression Algorithm" and the example there, which is not in this repository.
pack() gives exactly its bytes in all three modes. No source of an emulator or of another packer was read, nor
chips/spc7110.c of this core: test/rare.py uses this file to test that one.

The examples do not reach the states 15 to 18 and 34 to 38, and do not show where the states 5, 14, 20 and 33 lead after a
usual bit, and 5 and 41 after an unusual one. A slip of the pen in the text there would not be noticed.

They show two mistakes in the text: after an improbable symbol the value goes down by top+1, not by top-1, and
in mode 2 the bytes kept for later must be stored at buf_index AND 0Fh, not at buf_index.

The end of a packed stream: an unpacker that fetches a byte only when it needs the next bit reads exactly the packed
bytes and none behind them; one that keeps one byte ready reads at most one more. One that always unpacks whole tiles
of 32 bytes reads more if the length ends inside a tile (up to 38 were seen; keep 64 readable). What stands behind the
end never changes the result. If the length ends inside a row of pixels or a tile, the missing bytes are packed as zeros.
"""
import random
import sys

# How a context learns: 53 states. RARE is the share of the interval (of 128 to 256) for the less likely bit.
RARE = (
    90, 37, 17, 8, 3, 1, 90, 63, 44, 32, 23, 17, 12, 9, 7, 5, 4, 3, 2,
    90, 72, 58, 46, 38, 31, 25, 21, 17, 14, 11, 9, 8, 7, 5, 4, 4, 3, 2, 2,
    88, 77, 67, 59, 52, 46, 41, 37, 86, 79, 71, 65, 60, 55)
AFTER_RARE = (
    1, 6, 8, 10, 12, 15, 7, 19, 21, 22, 23, 25, 26, 28, 29, 31, 32, 34, 35,
    20, 39, 40, 42, 44, 45, 46, 25, 26, 26, 27, 28, 29, 30, 31, 33, 33, 34, 35, 36,
    39, 47, 48, 49, 50, 51, 44, 45, 47, 47, 48, 49, 50, 51)
AFTER_COMMON = [{5: 5, 18: 5, 38: 5, 46: 24, 52: 43}.get(state, state + 1) for state in range(53)]
SWAP = 80  # a rare bit that was nearly as likely as the other one (more than this) becomes the likely one


class Coder:
    """The part that reading and writing share: the interval and what each of the 32 contexts has learned."""

    def __init__(self):
        self.size = 256
        self.state = [0] * 32
        self.likely = [0] * 32

    def bit(self, context, wanted):
        """Code one bit and return it. The writer stores the wanted bit; the reader does not look at it."""
        state, bit = self.state[context], self.likely[context]
        common = self.size - RARE[state]
        if self.is_rare(common, wanted != bit):
            bit ^= 1
            self.size = RARE[state]
            self.state[context] = AFTER_RARE[state]
            if self.size > SWAP:
                self.likely[context] = bit
        else:
            self.size = common
            if common < 128:
                self.state[context] = AFTER_COMMON[state]
        while self.size < 128:
            self.size *= 2
            self.shift()
        return bit


class Reader(Coder):
    """Gets bits out of a packed stream. Behind its end it finds zeros."""

    def __init__(self, packed):
        super().__init__()
        self.packed = packed
        self.taken = 0            # bytes read so far
        self.byte = self.fetch()  # the last of them
        self.waiting = 0          # its bits that are not used yet; the first byte is used at once
        self.value = self.byte    # where the stream points to, counted from the start of the interval

    def fetch(self):
        self.taken += 1
        return self.packed[self.taken - 1] if self.taken <= len(self.packed) else 0

    def is_rare(self, common, _):
        if self.value < common:
            return False
        self.value -= common
        return True

    def shift(self):
        if not self.waiting:
            self.byte, self.waiting = self.fetch(), 8
        self.waiting -= 1
        self.value = self.value * 2 + (self.byte >> self.waiting & 1)


class Writer(Coder):
    """Makes a packed stream: it keeps the start of the interval, and that number is the stream."""

    def __init__(self):
        super().__init__()
        self.low = 0        # the last 8 + pending bits of the start; one bit more if a carry is on its way
        self.pending = 0
        self.out = bytearray()

    def is_rare(self, common, rare):
        if rare:
            self.low += common
        return rare

    def shift(self):
        self.low *= 2
        self.pending += 1
        if self.pending == 8:
            self.put(self.low >> 8)
            self.low &= 255
            self.pending = 0

    def put(self, byte):
        """Append a byte. If it is over 255, the bytes before it get the carry."""
        if byte > 255:
            at = len(self.out) - 1
            while self.out[at] == 255:
                self.out[at] = 0
                at -= 1
            self.out[at] += 1
        self.out.append(byte & 255)

    def finish(self):
        """Write out the whole start of the interval. Any bits behind it stay inside, as the interval is 128 or more."""
        while self.pending:
            self.shift()
        self.put(self.low)
        return bytes(self.out)


def code_symbol(coder, contexts, width, symbol):
    """Code the bits of a symbol, the highest one first. The bits so far, with a 1 before them, choose the context."""
    path = 1
    for place in reversed(range(width)):
        path = path * 2 + coder.bit(contexts[path], symbol >> place & 1)
    return path - (1 << width)


# Contexts for code_symbol (entry 0 is not used). Mode 0 has a set for each half of a byte.
# Modes 1 and 2 have a set for each of the five likenesses that likeness() tells apart.
NIBBLE_CONTEXTS = [[None, *range(first, first + 15)] for first in (0, 15)]
PIXEL_CONTEXTS = {
    1: [[None, like, 5 + 2 * like, 6 + 2 * like] for like in range(5)],
    2: [[None, 0, 1, 2, 3 + like, 8 + like, 13, 14, 15 + 2 * like, 16 + 2 * like, *range(25, 31)] for like in range(5)]}


def likeness(a, b, c):
    """A number for which of three pixels are alike: all, a and b, b and c, a and c, none."""
    if a == b:
        return 0 if b == c else 1
    return 2 if b == c else 3 if a == c else 4


def code_nibbles(coder, data, length):
    """Mode 0: half bytes, stored as the difference to the same half two bytes before."""
    for at in range(length):
        before = data[at - 2] if at > 1 else 0
        change = data[at] ^ before
        high = code_symbol(coder, NIBBLE_CONTEXTS[0], 4, change >> 4)
        low = code_symbol(coder, NIBBLE_CONTEXTS[1], 4, change & 15)
        data[at] = (high << 4 | low) ^ before


def rows_of_planes(mode, length):
    """For each row of 8 pixels: where its bytes stand, the one with the highest bit of the pixels first."""
    if mode == 1:
        return [(at, at + 1) for at in range(0, length, 2)]
    return [(at, at + 1, at + 16, at + 17) for at in range(0, length, 2) if not at & 16]


def code_pixels(coder, data, length, mode):
    """Modes 1 and 2: pixels, stored as their place in a list that has the likely colours in front."""
    width = 2 * mode
    left = 3 - mode                   # mode 1 looks at the last pixel but one, mode 2 at the last one
    seen = [0] * 9                    # the last pixels; 8 back is the one above, 9 back the one above to the left
    recent = list(range(1 << width))  # colours, the last used one first
    for places in rows_of_planes(mode, length):
        row = [0] * width
        for x in range(7, -1, -1):
            wanted = 0
            for place in places:
                wanted = wanted * 2 + (data[place] >> x & 1)
            a, b, c = seen[-left], seen[-8], seen[-9]
            recent = list(dict.fromkeys([a] + recent))
            order = list(dict.fromkeys([a, b, c] + recent))
            pixel = order[code_symbol(coder, PIXEL_CONTEXTS[mode][likeness(a, b, c)], width, order.index(wanted))]
            seen = seen[1:] + [pixel]
            row = [byte * 2 + (pixel >> (width - 1 - plane) & 1) for plane, byte in enumerate(row)]
        for place, byte in zip(places, row):
            data[place] = byte


def code_all(coder, data, mode):
    """Send data through the coder and return what comes out: the same for a Writer, the unpacked data for a Reader."""
    if mode not in (0, 1, 2):
        raise ValueError("the mode must be 0, 1 or 2")
    work = bytearray(data) + bytes(-len(data) % 32)
    if mode == 0:
        code_nibbles(coder, work, len(data))
    else:
        code_pixels(coder, work, len(data), mode)
    return bytes(work[:len(data)])


def pack(data, mode):
    """Return data as a packed stream (without the entry in the directory of the cartridge)."""
    writer = Writer()
    code_all(writer, data, mode)
    return writer.finish()


def unpack(packed, mode, length):
    """Return the first bytes, as many as length, of what is in a packed stream."""
    return code_all(Reader(packed), bytes(length), mode)


def made_up_data(rng, length):
    """Give pairs of a name and data of this length."""
    yield "zeros", bytes(length)
    yield "ones", b"\xff" * length
    yield "noise", rng.randbytes(length)
    level, slow = 128, bytearray()
    for _ in range(length):
        level = min(255, max(0, level + rng.choice((-1, 0, 0, 1))))
        slow.append(level)
    yield "slow", bytes(slow)
    tiles = [bytes(rng.choice((0, 255, 60, 126, rng.randrange(256))) for _ in range(32)) for _ in range(6)]
    yield "tiles", b"".join(rng.choice(tiles) for _ in range(length // 32 + 1))[:length]
    for share in (30, 300, 3000):
        yield f"1 bit of {share}", bytes(sum((rng.randrange(share) == 0) << i for i in range(8)) for _ in range(length))
    calm = bytearray()
    while len(calm) < length:  # long quiet parts, then noise
        calm += bytes([rng.choice((0, 0, 255, 85))]) * rng.randrange(1, 900) + rng.randbytes(rng.randrange(1, 40))
    yield "quiet and loud", bytes(calm[:length])


def check_case(data, mode, rng):
    """Pack and unpack data. The bytes behind the packed ones must not matter and must not be read."""
    packed = pack(data, mode)
    for behind in (b"", bytes(40), b"\xff" * 40, rng.randbytes(40)):
        reader = Reader(packed + behind)
        if code_all(reader, bytes(len(data)), mode) != data:
            return "comes back wrong"
        if reader.taken != len(packed):
            return f"{reader.taken} bytes were read, not {len(packed)}"
    return ""


def check_stream(length, mode, rng):
    """Any bytes are a valid stream: unpack made-up ones and pack that again. Their number must lie in the interval.

    The runs of zero bytes in it make carries that go through many bytes.
    """
    stream = b""
    while len(stream) < 2 * length + 100:
        stream += rng.randbytes(rng.randrange(1, 30)) + bytes(rng.randrange(20))
    packed = pack(unpack(stream, mode, length), mode)
    off = int.from_bytes(stream[:len(packed)], "big") - int.from_bytes(packed, "big")
    return "" if 0 <= off < 256 << 8 else "an unpacked stream packs to another stream"


def read_examples(name):
    """Read a file with a line "text ..." and, for each mode, a line "mode N" and lines of hex numbers below it."""
    text, packed, mode = b"", {}, None
    with open(name, encoding="ascii") as file:
        for line in file.read().splitlines():
            if line.startswith("text "):
                text = line[5:].encode("ascii")
            elif line.startswith("mode "):
                mode = int(line[5:])
                packed[mode] = b""
            elif line.strip() and not line.startswith("#"):
                packed[mode] += bytes.fromhex(line)
    return text, packed


def check(examples=None):
    """Run the self-check. Return 0 if all is well, 1 if not."""
    rng = random.Random(7110)
    cases, wrong = 0, []

    def note(name, answer):
        nonlocal cases
        cases += 1
        if answer:
            wrong.append(f"{name}: {answer}")

    for mode in range(3):
        for length in (0, 1, 2, 3, 15, 16, 17, 18, 31, 32, 33, 47, 48, 49, 63, 64, 65, 500, 4096, 4097, 9999):
            for name, data in made_up_data(rng, length):
                note(f"mode {mode}, {length} bytes, {name}", check_case(data, mode, rng))
        for _ in range(300):
            length = rng.randrange(1, 200)
            note(f"mode {mode}, {length} bytes, short noise", check_case(rng.randbytes(length), mode, rng))
        for length in [32] * 200 + [256] * 200 + [8192] * 2:
            note(f"mode {mode}, {length} bytes from a made-up stream", check_stream(length, mode, rng))
    if examples:
        text, streams = read_examples(examples)
        for mode, packed in streams.items():
            note(f"example, mode {mode}, unpack", "" if unpack(packed, mode, len(text)) == text else "wrong text")
            note(f"example, mode {mode}, pack", "" if pack(text, mode) == packed else "other bytes")
    for line in wrong:
        print("WRONG", line)
    print(f"{cases} cases, {len(wrong)} wrong")
    return 1 if wrong else 0


def main(args):
    if args and args[0] == "--check" and len(args) < 3:
        return check(*args[1:])
    if len(args) != 3 or args[0] not in ("0", "1", "2"):
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    with open(args[1], "rb") as file:
        data = file.read()
    packed = pack(data, int(args[0]))
    with open(args[2], "wb") as file:
        file.write(packed)
    print(f"{len(data)} bytes packed to {len(packed)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
