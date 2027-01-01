#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/programs.py RUN [WORD...] [options]: runs the test programs of test/programs.txt with the core and says which fail.

RUN is run.c with all parts of the core (test/run.sh builds it).  WORD: only programs with this in their line.

  --roms=DIR    the folder nes-test-roms (default: build/ext/nes-test-roms of this repository)
  --coin=FILE   AccuracyCoin.nes, from github.com/100thCoin/AccuracyCoin; its README.md beside it has the error codes
  --jobs=N      so many at once; 3
  --all         a line for each program, not only for those that fail
  --look=DIR    writes the last picture of each program that has to be looked at (and those that somebody has looked at)
                to DIR, twelve on a sheet, as PNG.  Needs Pillow

What is counted: "right", "wrong", and "to look at": nobody has looked at them yet, or there is nothing one could compare
with, so they say nothing about the core, but that it shows something at all.  Programs in the folder that the list does
not know are an error.  Returns 1 if anything is wrong.
"""
import array
import concurrent.futures
import math
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PICTURES = []                           # how many each program has made


def options(args):
    o = {"roms": os.path.join(HERE, "../../../build/ext/nes-test-roms"), "coin": "", "jobs": "3", "all": "", "look": ""}
    words = []
    for a in args:
        m = re.fullmatch(r"--(\w+)(?:=(.*))?", a)
        if not m:
            words.append(a)
        elif m[1] in o:
            o[m[1]] = m[2] if m[2] is not None else "1"
        else:
            sys.exit(f"programs.py: {a}?")
    return o, words


def read_list(name):
    lines = []
    for n, text in enumerate(open(name, encoding="utf-8"), 1):
        text = text.strip()
        if not text or text[0] == "#":
            continue
        f = [x.strip() for x in text.split("|")]
        if len(f) not in (5, 6):
            sys.exit(f"{name}:{n}: PART | FILE | PICTURES | BUTTONS | HOW [| NOTE]")
        lines.append({"part": f[0], "file": f[1], "pictures": int(f[2]), "do": [] if f[3] == "-" else f[3].split(),
                      "how": f[4].split(" ", 1)[0], "want": f[4].partition(" ")[2], "text": text})
    return lines


def arguments(line):
    """What stands in the column BUTTONS, for run.c."""
    a = ["-n", str(line["pictures"]), "-e", "1", "--text"]
    for w in line["do"]:
        if w in ("pal", "dendy"):
            a += ["-x", w]
        elif w.startswith("reset:"):
            a += ["-r", w[6:]]
        elif w.startswith("letters:"):
            a += ["-a", w[8:]]
        else:
            a += ["-b", w]
    if line["how"] == "screen":         # that is the last thing it says; if it fails it runs to the end
        for w in line["want"].split(" or "):
            a += ["-u", w]
    return a


def last_words(said):
    """The end of what it wrote, in one line."""
    screen = said.partition("PICTURE ")[0].replace("SCREEN\n", "")
    text = said.partition("STATUS ")[2]
    return " / ".join(x.strip() for x in (text or screen).split("\n") if x.strip())[-300:]


# ---------------------------------------------------------------- AccuracyCoin

def coin_tests(rom):
    """The pages and tests from the table in the program itself (TableTable and TestPages in its source): at 8100 the
    addresses of the pages; a page is its name, FF, then for each test its name, FF, the address of its result and of its
    code; FF ends it.  The characters F0-F4 stand for words."""
    short = {0xF0: " indirect", 0xF1: " zeropage", 0xF2: " absolute", 0xF3: " immediate", 0xF4: "Unofficial "}
    at = 0x100

    def word(p):
        return rom[p] | rom[p + 1] << 8

    def name(p):
        end = rom.index(0xFF, p)
        return "".join(short.get(c, chr(c)) for c in rom[p:end]), end + 1

    first = word(at) - 0x8000
    pages = []
    for p in range(at, first, 2):
        title, q = name(word(p) - 0x8000)
        tests = []
        while rom[q] != 0xFF:
            test, q = name(q)
            if word(q) >= 0x400:        # the others only show what was in the memory when the power came
                tests.append((" ".join(test.split()), word(q)))
            q += 4
        pages.append((title, tests))
    return pages


def coin_codes(readme):
    """What the numbers of the errors mean: "### NAME" and below it "  N: text"."""
    codes, name = {}, ""
    if os.path.exists(readme):
        for x in open(readme, encoding="utf-8"):
            if x.startswith("### "):
                name = x[4:].strip().lower()
            m = re.match(r"\s*([0-9A-Z]): (.*)", x)
            if m and name:
                codes[name, m[1]] = m[2].strip()
    return codes


def coin(run, line, file):
    with tempfile.NamedTemporaryFile() as ram:
        p = subprocess.run([run, file, *arguments(line), "-d", ram.name], capture_output=True, text=True, timeout=300)
        if p.returncode:
            return "wrong", p.stderr.strip()[-300:] or f"ended with {p.returncode}", ""
        ram = ram.read()
    PICTURES.append(line["pictures"])
    rom = open(file, "rb").read()[16:]
    codes = coin_codes(os.path.join(os.path.dirname(file), "README.md"))
    lines, bad, good = [], [], 0
    if ram[0x35]:                       # RunningAllTests in its source
        bad.append("  it was not through")
    for title, tests in coin_tests(rom):
        said = []
        for test, at in tests:
            v = ram[at]                 # bit 0: passed, and which of several right ways; 2: failed, and the error
            if v & 1 and v != 0xFF:
                good += 1
                said.append(f"{test}: ok" + (f" ({v >> 2})" if v > 1 else ""))
                continue
            code = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[v >> 2 & 31] if v & 2 else "not run"
            why = codes.get((test.lower(), code), "")
            said.append(f"{test}: FAIL {code}")
            bad.append(f"  {title} / {test}: error {code}" + (f": {why}" if why else ""))
        lines.append(f"  {title}: " + ", ".join(said))
    head = f"{good} of {good + len(bad)} passed"
    return "wrong" if bad else "right", "\n".join([head] + bad), "\n".join([head] + lines)


# ---------------------------------------------------------------- one program

def between(wav):
    """How loud it is between the first two sounds, in percent of the first.  Loud is the deviation of a tenth of a second
    from its mean; a sound is what has half of the loudest."""
    s = array.array("h", open(wav, "rb").read()[44:])
    n, loud = 3200, []
    for i in range(0, len(s) - n + 1, n):
        part = s[i:i + n]
        mean = sum(part) / n
        loud.append(math.sqrt(sum((x - mean) ** 2 for x in part) / n))
    half = max(loud, default=0) / 2
    first = next((i for i, x in enumerate(loud) if x > half), 0)
    begin = next((i for i, x in enumerate(loud) if i > first and x <= half), 0)
    end = next((i for i, x in enumerate(loud) if i > begin and x > half), 0)
    if not half or end - begin < 20:    # two seconds: it has to play something there
        return 100.0
    return max(loud[begin + 1:end - 1]) * 100 / max(loud)


def one(run, line, file, shot):
    if line["how"] == "coin":
        return coin(run, line, file)
    more, percent = ["-p", f"{line['pictures'] - 1}:{shot}"] if shot else [], 0
    with tempfile.NamedTemporaryFile() as sound:
        if line["how"] == "quiet":
            more += ["-w", sound.name]
        try:
            p = subprocess.run([run, file, *arguments(line), *more], capture_output=True, text=True, timeout=300,
                               encoding="latin-1")
        except subprocess.TimeoutExpired:
            return "wrong", "it never ended", ""
        if line["how"] == "quiet" and not p.returncode:
            percent = between(sound.name)
    said = p.stdout
    if line["how"] == "refused":
        good = p.returncode == 1 and "refused" in p.stderr
        return "right" if good else "wrong", p.stderr.strip() or "it was taken", p.stderr.strip()
    if p.returncode:
        return "wrong", p.stderr.strip()[-600:] or f"ended with {p.returncode}", ""
    picture = re.search(r"^PICTURE (\w+), (\d+) colours, the (\d+)th; loudest sample (\d+)", said, re.M)
    loudest, last = int(picture[4]), last_words(said)
    PICTURES.append(int(picture[3]) + 1)
    m = re.search(r"^STATUS (\w\w)", said, re.M)
    status = int(m[1], 16) if m else None
    if line["how"] == "status":
        now = f"status {status}: {last}"
        return "right" if status is not None and str(status) in line["want"].split() else "wrong", now, now
    if line["how"] == "quiet":
        now = f"status {status}, {percent:.1f} percent between the sounds"
        return "right" if status == 0 and percent <= int(line["want"]) else "wrong", now, now
    if line["how"] == "hear":
        return "look" if loudest else "wrong", "no sound", f"loudest sample {loudest}"
    if line["how"] == "blank":
        return "right" if picture[2] == "1" else "wrong", f"{picture[2]} colours", "one colour"
    if line["how"] == "screen":
        screen = said.partition("PICTURE ")[0]
        good = any(x in screen for x in line["want"].split(" or "))
        return "right" if good else "wrong", last or "(nothing on the screen)", last
    if line["how"] == "picture":
        good = picture[1] in line["want"].split()
        return "right" if good else "wrong", f"the picture is {picture[1]} now", picture[1]
    if line["how"] == "look":
        blank = picture[2] == "1"
        return "wrong" if blank else "look", "one colour and nothing else", f"{picture[1]}, {picture[2]} colours"
    sys.exit(f"what is {line['how']}?")


def sheets(shots, to):
    from PIL import Image, ImageDraw

    for k in range(0, len(shots), 12):
        sheet = Image.new("RGB", (4 * 260, 3 * 256), "white")
        for i, (name, file) in enumerate(shots[k:k + 12]):
            at = (i % 4 * 260 + 2, i // 4 * 256)
            if os.path.exists(file):
                sheet.paste(Image.open(file), (at[0], at[1] + 14))
                os.remove(file)
            ImageDraw.Draw(sheet).text(at, name[-42:], "black")
        sheet.save(os.path.join(to, f"sheet{k // 12:02d}.png"))


def main():
    begun = time.monotonic()
    o, words = options(sys.argv[1:])
    if not words or not os.access(words[0], os.X_OK):
        sys.exit(__doc__)
    run, words = os.path.abspath(words[0]), words[1:]
    lines = read_list(os.path.join(HERE, "programs.txt"))
    counts, bad, shots, todo = {}, 0, [], []
    known = {x["file"] for x in lines}
    for d, _, files in os.walk(o["roms"]):
        for f in files:
            name = os.path.relpath(os.path.join(d, f), o["roms"])
            if f.lower().endswith((".nes", ".fds")) and name not in known:
                print(f"{name} is not in programs.txt")
                bad = 1
    for x in lines:
        file = o["coin"] if x["how"] == "coin" else os.path.join(o["roms"], x["file"])
        if words and not any(w in x["text"] for w in words):
            continue
        if not file or not os.path.exists(file):
            print(f"{x['file']}: skipped, it is not here")
            continue
        shot = os.path.join(o["look"], f"{len(shots)}.ppm") if o["look"] and x["how"] in ("look", "picture", "blank") else ""
        if shot:
            shots.append((x["file"], shot))
        todo.append((x, file, shot))
    with concurrent.futures.ThreadPoolExecutor(int(o["jobs"])) as pool:
        for (x, *_), (result, wrong, all_) in zip(todo, pool.map(lambda t: one(run, *t), todo)):
            c = counts.setdefault(x["part"], {"right": 0, "wrong": 0, "look": 0})
            c[result] += 1
            name = f"{x['part']} {x['file']}" + (f" [{' '.join(x['do'])}]" if x["do"] else "")
            if result == "wrong":
                bad = 1
                print(f"WRONG {name}: {wrong}")
            elif o["all"]:
                print(f"{result} {name}: {all_}")
            if x["how"] == "coin":
                print(f"{x['file']}: {all_}")
            sys.stdout.flush()
    if shots:
        sheets(shots, o["look"])
    print(f"{sum(PICTURES)} pictures in {time.monotonic() - begun:.0f} seconds")
    for part, c in counts.items():
        print(f"{part}: {c['right']} right, {c['wrong']} wrong" + (f", {c['look']} to look at" if c["look"] else ""))
    return bad


sys.exit(main())
