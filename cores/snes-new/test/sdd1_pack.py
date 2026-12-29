#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Packs data for the S-DD1, the unpacking chip of two Super NES games.

Use:  sdd1_pack.py IN OUT [HEADER]     HEADER is 0 to 15 (planes * 4 + near); without it all 16 are tried
      sdd1_pack.py --check             packs and unpacks many kinds of data and compares

Sources: Super Famicom Development Wiki, "S-DD1" (its chapter "A Possible Design of a Compressor" says how to pack), and
Fullsnes, "SNES Cart S-DD1 Decompression Algorithm". No source of an emulator or of another packer was read, nor
chips/sdd1.c of this core: test/rare.py uses this file to test that one.

How the format works:
- The data is cut into single bits. Each bit belongs to a bit plane. The header's planes value says how.
- Some earlier bits of the same plane, and whether the plane is odd, choose a context. A context knows which bit is the
  likely one, and its state says which of 8 codes is in use. Not the bit is stored, but if it was the unlikely one.
- Code N stores a run: one 0 bit for 2^N likely bits in a row, or a 1 and N more bits for a shorter run of likely bits
  with an unlikely one behind it.
- There is only one open run for each code. All contexts that use this code now take their bits from it, in turn.
- The chip reads the word of a run when it needs the FIRST bit of the run. So the words stand in the order in which the
  runs begin, not in the order in which they end.

The packed data has no length in it: the unpacker must be told how many bytes it has to make. An unpacker that reads
ahead may touch a byte or two behind the end of the packed data; their value does not matter.
"""

import argparse
import itertools
import random
import sys

MODE7 = 3                                                   # planes value: each byte has one bit of each of the 8 planes
PLANE_COUNT = {0: 2, 1: 8, 2: 4}                            # the other planes values: bytes of two planes in turn
NEAR_BITS = ((1, 7, 8, 9), (1, 8, 9), (1, 7, 8), (1, 2, 8, 9))      # which earlier bits count, 1 = the one just before

# The 33 states: 0 is the start, 1 to 24 are the normal ones, 25 to 32 are only used in the beginning, to learn fast.
CODE = [0] + [code for code in range(8) for _ in range(4 if code < 4 else 2)] + list(range(8))
AFTER_FULL = [25, *range(2, 25), 24, *range(26, 33), 24]            # next state when a run ends with a likely bit
AFTER_MISS = [25, 1, *range(1, 24), 1, 2, 4, 8, 12, 16, 18, 22]     # next state when a run ends with an unlikely bit
FLIP_STATES = (0, 1)                                                # here an unlikely bit becomes the likely one

FULL_WORD = "0"


def miss_word(code, likely_bits):
    """The word for a run that ends with an unlikely bit after some likely ones."""
    missing = (1 << code) - 1 - likely_bits
    return "1" + "".join(str(missing >> n & 1) for n in range(code))    # lowest bit first


def asked_bits(planes, length):
    """Gives (plane, byte number, bit number) for each bit, in the order in which the unpacker makes them.

    Two planes are always made together, bit by bit. So for an odd length it also asks for one byte behind the end."""
    if planes == MODE7:
        for place in range(length):
            for plane in range(8):
                yield plane, place, plane
        return
    for place in range(0, length, 2):
        plane = place // 16 * 2 % PLANE_COUNT[planes]
        for bit in range(7, -1, -1):
            yield plane, place, bit
            yield plane + 1, place + 1, bit


def pack(data, planes, near):
    """Packs the bytes with the given header values (0 to 3 each)."""
    if planes not in range(4) or near not in range(4):
        raise ValueError("planes and near must be 0 to 3")
    mask = sum(1 << n - 1 for n in NEAR_BITS[near])
    history = [0] * 8                           # the last 9 bits of each plane
    contexts = {}                               # (odd plane?, near bits) -> [state, likely bit]
    words = [f"{planes:02b}{near:02b}"]         # the header, then one word for each run
    open_runs = {}                              # code -> [number of its word, likely bits so far]

    for plane, place, bit in asked_bits(planes, len(data)):
        context = contexts.setdefault((plane & 1, history[plane] & mask), [0, 0])
        state, likely = context
        # The byte behind an odd end is thrown away later, so its bits are free: take the likely ones, they cost least.
        value = data[place] >> bit & 1 if place < len(data) else likely
        history[plane] = (history[plane] << 1 | value) & 0x1FF

        code = CODE[state]
        if code not in open_runs:
            # Keep the place in the order now. The word for a full run is also right for a run that is still open when
            # the data ends: the unpacker then has likely bits left over, and nobody asks for them.
            open_runs[code] = [len(words), 0]
            words.append(FULL_WORD)
        run = open_runs[code]
        if value != likely:
            words[run[0]] = miss_word(code, run[1])
            context[0] = AFTER_MISS[state]
            if state in FLIP_STATES:
                context[1] = value
            del open_runs[code]
        else:
            run[1] += 1
            if run[1] == 1 << code:
                context[0] = AFTER_FULL[state]
                del open_runs[code]

    bits = "".join(words)
    size = (len(bits) + 7) // 8
    return int(bits.ljust(size * 8, "0"), 2).to_bytes(size, "big")


def pack_best(data):
    """Packs with all 16 headers and gives the shortest result (the lowest header if some are equal)."""
    return min((pack(data, header >> 2, header & 3) for header in range(16)), key=len)


def unpack(packed, length):
    """A plain and slow unpacker, only for the self-check. It shares the tables at the top with pack(), but no code."""
    stream = (byte >> shift & 1 for byte in packed for shift in range(7, -1, -1))

    def take():
        bit = next(stream, None)
        if bit is None:
            raise ValueError("the packed data ends too early")
        return bit

    planes = take() * 2 + take()
    near = NEAR_BITS[take() * 2 + take()]
    earlier = [[0] * 9 for _ in range(8)]       # all bits of each plane so far
    memory = {}                                 # context -> (state, likely bit)
    waiting = [[] for _ in range(8)]            # for each code: what is left of its run, 1 = unlikely

    def new_run(code):
        if take() == 0:
            return [0] * 2 ** code
        missing = sum(take() * 2 ** n for n in range(code))
        return [0] * (2 ** code - 1 - missing) + [1]

    def make_bit(plane):
        context = plane % 2, *(earlier[plane][-n] for n in near)
        state, likely = memory.get(context, (0, 0))
        run = waiting[CODE[state]]
        if not run:
            run += new_run(CODE[state])
        unlikely = run.pop(0)
        bit = 1 - likely if unlikely else likely
        if not run and unlikely:
            memory[context] = AFTER_MISS[state], bit if state in FLIP_STATES else likely
        elif not run:
            memory[context] = AFTER_FULL[state], likely
        earlier[plane].append(bit)
        return bit

    out = bytearray()
    if planes == MODE7:
        while len(out) < length:
            out.append(sum(make_bit(plane) << plane for plane in range(8)))
        return bytes(out)
    rows = itertools.cycle([plane for plane in range(0, PLANE_COUNT[planes], 2) for _ in range(8)])
    while len(out) < length:
        plane = next(rows)
        pair = [0, 0]
        for _ in range(8):
            pair[0] = pair[0] * 2 + make_bit(plane)
            pair[1] = pair[1] * 2 + make_bit(plane + 1)
        out += bytes(pair)
    return bytes(out[:length])


def slow_bytes(length, dice):
    """Bytes that go up or down a little from time to time."""
    value, out = dice.randrange(256), bytearray()
    for _ in range(length):
        value = (value + dice.choice((-1, 0, 0, 0, 0, 1))) % 256
        out.append(value)
    return bytes(out)


def tile_bytes(length, depth, dice):
    """Tiles of 8x8 points with 2, 4 or 8 bit planes, in the byte order of the console: simple shapes and some dirt."""
    out = bytearray()
    while len(out) < length:
        back, front = dice.randrange(1 << depth), dice.randrange(1 << depth)
        slope, edge = dice.randrange(-2, 3), dice.randrange(-4, 12)
        points = [[front if x + slope * y > edge else back for x in range(8)] for y in range(8)]
        if dice.random() < 0.3:
            points[dice.randrange(8)][dice.randrange(8)] = dice.randrange(1 << depth)
        for plane in range(0, depth, 2):
            for row in points:
                for one in (plane, plane + 1):
                    out.append(sum((point >> one & 1) << 7 - x for x, point in enumerate(row)))
    return bytes(out[:length])


def rare_bytes(length, tries, dice):
    """Noise in which a bit is 1 only when all of some tries say so."""
    value = (1 << 8 * length) - 1
    for _ in range(tries):
        value &= int.from_bytes(dice.randbytes(length), "big")
    return value.to_bytes(length, "big")


def samples(length, header, dice):
    """Gives the test data of one length."""
    yield bytes(length)
    yield b"\xff" * length
    yield dice.randbytes(length)
    yield rare_bytes(length, 5, dice)
    yield slow_bytes(length, dice)
    for depth in (2, 4, 8):
        yield tile_bytes(length, depth, dice)
    yield bytes(16 * (n // 40 % 3) + (n % 8 > 4) for n in range(length))        # flat picture, one byte for each point
    # Any stream unpacks to something. Noise as a stream gives data that needs all codes, run lengths and states.
    for tries in (1, 2, 4):
        yield unpack(bytes([header << 4 | 15]) + rare_bytes(8 * length + 9, tries, dice), length)


def check():
    """Packs and unpacks many samples; stops at the first wrong one and gives the number of cases."""
    # Words that the article shows, and two streams worked out by hand from the texts.
    known = [(miss_word(1, 1), "10"), (miss_word(1, 0), "11"), (miss_word(4, 15), "10000"), (miss_word(4, 14), "11000"),
             (miss_word(4, 11), "10010"), (miss_word(4, 3), "10011"), (miss_word(4, 0), "11111"),
             (pack(b"\x00\x10\x02", 3, 0), b"\xc0\x1f\x40"),    # here a run ends after a later run has ended
             (pack(b"\x80", 0, 0), b"\x08\xa0")]                # here the likely bit changes, and the length is odd
    for got, wanted in known:
        if got != wanted:
            raise SystemExit(f"wrong: {got!r} and not {wanted!r}")
    cases = len(known)
    dice = random.Random(1996)
    lengths = [*range(1, 35), 47, 48, 49, 63, 64, 65, 127, 128, 129, 255, 256, 257, 500, 1023, 4096, 5001]
    for length in lengths:
        for header in range(16):
            for number, data in enumerate(samples(length, header, dice)):
                if unpack(pack(data, header >> 2, header & 3), length) != data:
                    raise SystemExit(f"wrong: sample {number}, length {length}, header {header}")
                cases += 1
    for length in (0, 1, 33, 64, 700):
        data = tile_bytes(length, 4, dice)
        best = pack_best(data)
        if unpack(best, length) != data or any(len(pack(data, n >> 2, n & 3)) < len(best) for n in range(16)):
            raise SystemExit(f"wrong: the best header for length {length}")
        cases += 1
    return cases


def main():
    parser = argparse.ArgumentParser(description="Packs a file for the S-DD1 chip.")
    parser.add_argument("source", metavar="IN", nargs="?")
    parser.add_argument("target", metavar="OUT", nargs="?")
    parser.add_argument("header", metavar="HEADER", nargs="?", type=lambda text: int(text, 0),
                        help="0 to 15: planes * 4 + near; without it the shortest of all 16 is taken")
    parser.add_argument("--check", action="store_true", help="run the self-check")
    args = parser.parse_args()
    if args.check:
        print(f"{check()} cases, all right")
        return
    if args.target is None:
        parser.error("IN and OUT are needed")
    if args.header is not None and args.header not in range(16):
        parser.error("HEADER must be 0 to 15")
    with open(args.source, "rb") as file:
        data = file.read()
    packed = pack_best(data) if args.header is None else pack(data, args.header >> 2, args.header & 3)
    with open(args.target, "wb") as file:
        file.write(packed)
    print(f"{len(data)} bytes packed to {len(packed)}, header {packed[0] >> 4}")


if __name__ == "__main__":
    sys.exit(main())
