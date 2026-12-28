#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""unziptest.py --zip Frog2000-sdcard.zip --vm DIR [--old ZIP] [--artpack ZIP] [--work DIR]

The lines of README-Frog2000.txt "Updating your card", run for real: a FAT32
card as a user has it (an older Frog2000, about 1500 made-up games with long and
accented names under /rom and /roms, saves, states, art pack, own art, name
cache, settings, results, logs, old job files, bisrv.asd in small letters) is
mounted by a Linux kernel in an x86 QEMU at "/Volumes/NO NAME", the zip lies
in ~/Downloads, and the README's own line is run by sh with Info-ZIP unzip;
then, on a second copy of the card, the cp line for an unpacked zip.  The
card is read back with mtools and compared: every file that is not Frog2000's
own must be there under the same name with the same content, every file of the
zip must have arrived, /bios must hold one file in a safe number of
directory slots (fatprobe.py), fsck must find nothing, and the README's check
line (run here, with shasum) must say what is true.

DIR holds a kernel with vfat and virtio_blk built in and a static busybox:
Ubuntu's linux-image-*-generic (boot/vmlinuz-*) and busybox-static
(usr/bin/busybox) unpacked with dpkg -x.  Without them, or qemu-system-x86_64,
the test is skipped (exit 77, "SKIP").

Not a Mac: macOS's FAT driver, cp -X and "._" files are not tested here."""
import argparse
import glob
import hashlib
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
CARD = "/Volumes/NO NAME"
FAILS = []


def ok(c, what, got=""):
    print("%s  %s%s" % ("ok  " if c else "FAIL", what, "" if c else "  [%s]" % (got,)))
    if not c:
        FAILS.append(what)


def put(root, name, data):
    p = os.path.join(root, name)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(data)


def tree(root):
    out = {}
    for d, _, files in os.walk(root):
        for f in files:
            p = os.path.join(d, f)
            with open(p, "rb") as h:
                out[os.path.relpath(p, root)] = hashlib.sha256(h.read()).hexdigest()
    return out


def games(root, rnd, n=1500):
    """Made-up games: short files with long, accented and Japanese names."""
    words = ("Super Dragon Légende Pokétan Étoile Ninja Über Straße Mañana Quest Racer World Star ポケット 伝説 "
             "Kingdom Battle Championship Edition").split()
    folders = [("roms/SNES", "smc", 400), ("roms/Gameboy Advance", "gba", 300), ("rom/gb", "zip", 250),
               ("roms/Gameboy Color", "gbc", 200), ("roms/NES", "nes", 200), ("rom/Sega Genesis", "md", 150)]
    for d, ext, k in folders:
        for i in range(k * n // 1500):
            name = " ".join(rnd.choice(words) for _ in range(rnd.randint(1, 9)))
            put(root, "%s/%s %d (USA, Europe) [!].%s" % (d, name, i, ext), rnd.randbytes(rnd.randint(200, 3000)))
    for g in ("Star Fog", "Super Mango World 2 - Yucca_s Island", "Super Mango Kart",
              "Super Mango RPG - Legend of the Seven Ferns", "Super Meteors",
              "Donkey Zap Country 2 - Daisy_s Trek Quest"):
        put(root, "roms/SNES/%s.smc" % g, rnd.randbytes(5000))
        put(root, "save/snes/%s.sta" % g, rnd.randbytes(3000))
        put(root, "save/snes/%s.sav" % g, rnd.randbytes(300))


def user_card(root, a, rnd):
    with zipfile.ZipFile(a.old or a.zip) as z:
        for n in z.namelist():
            if n.endswith("/"):
                os.makedirs(os.path.join(root, n), exist_ok=True)
            else:
                put(root, n, z.read(n) + (b"" if a.old else b"\nolder\n"))
    boot = os.path.join(root, "bios/BISRV.ASD")
    if os.path.exists(boot):
        os.rename(boot, os.path.join(root, "bios/bisrv.asd"))
    games(root, rnd)
    if a.artpack:
        with zipfile.ZipFile(a.artpack) as z:
            for n in z.namelist():
                if not n.endswith("/"):
                    put(root, n, z.read(n))
    for n in ("system/art/snes.pak", "system/art/gb.pak", "README-artpack.txt"):
        if not a.artpack:
            put(root, n, rnd.randbytes(100000))
    for n in ("roms/SNES/art/Star Fog.png", "rom/gb/art/Étoile 1.jpg", "system/cache/snes.ids", "system/cache/gb.ids",
              "system/ui/ui.dat", "system/bios/gba_bios.bin", "system/frog2000-log.txt", "system/frog2000-log.old.txt",
              "system/frog2000-tear-flip", "system/frog2000-tear-off", "system/frog2000-tear-trim",
              "system/frog2000-superfx-off", "bench/results/Omni-Bench-001.txt", "bench/results/states-001.txt",
              "bench/homebrew.fbench", "bench/states.fbench", "bench/my own.fbench",
              "Resources/stock.dat", "ROMS2/readme.txt", "saves/old.srm", "Notes für später.txt"):
        put(root, n, rnd.randbytes(700))


def newc(out, entries):
    """A cpio archive: (name, mode, content)."""
    with open(out, "wb") as f:
        for i, (n, mode, data) in enumerate(entries + [("TRAILER!!!", 0, b"")]):
            b = n.encode() + b"\0"
            f.write(("070701" + "%08x" * 13 % (i + 1, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(b), 0)).encode() + b)
            f.write(b"\0" * (-(110 + len(b)) % 4) + data + b"\0" * (-len(data) % 4))


def initramfs(out, a, busybox, script):
    ent, seen = [], set()

    def add(name, mode, data=b""):
        parts = name.split("/")
        for i in range(1, len(parts)):
            d = "/".join(parts[:i])
            if d not in seen:
                seen.add(d)
                ent.append((d, 0o040755, b""))
        if name not in seen:
            seen.add(name)
            ent.append((name, mode, data))

    def program(path, name):
        path = os.path.realpath(path)
        for lib in re.findall(r"(/\S+) \(0x", subprocess.check_output(["ldd", path]).decode()):
            add(lib.lstrip("/"), 0o100755, open(lib, "rb").read())
        add(name, 0o100755, open(path, "rb").read())

    add("bin/busybox", 0o100755, open(busybox, "rb").read())
    for n in ("mount", "umount", "mkdir", "sync", "poweroff", "ls"):
        add("bin/" + n, 0o120777, b"busybox")
    program("/usr/bin/dash", "bin/sh")   # busybox's own sh would run its own unzip, cp and find
    program("/usr/bin/unzip", "usr/bin/unzip")
    program("/usr/bin/cp", "usr/bin/cp")
    program("/usr/bin/find", "usr/bin/find")
    for d in ("proc", "dev", CARD[1:]):
        add(d + "/x", 0o100644)
    add("root/Downloads/Frog2000-sdcard.zip", 0o100644, open(a.zip, "rb").read())
    add("init", 0o100755, script.encode())
    newc(out, ent)


def readme_lines(text):
    """The lines to paste: they stand alone and start at the margin."""
    l = [x for x in text.split("\n") if re.match(r"unzip -o|cp -RX|find |diskutil|\(cd ", x)]
    want = ["unzip -o ~/Downloads/Frog2000-sdcard.zip", "cp -RX ~/Downloads/Frog2000-sdcard/.", "find ", "diskutil eject",
            "(cd "]
    got = [next((x for x in l if x.startswith(w)), None) for w in want]
    ok(None not in got and all('"%s' % CARD in x for x in got), "the README has all five lines", l)
    return got


def run_vm(a, kernel, busybox, img, lines, work, name):
    script = """#!/bin/sh
export PATH=/bin:/usr/bin HOME=/root
mount -t proc proc /proc; mount -t devtmpfs dev /dev
mount -t vfat -o utf8,iocharset=cp437,codepage=437,shortname=mixed /dev/vda1 "%s" || poweroff -f
cd /root
%s
echo "RC=$?"
ls "%s/bios"
umount "%s"; sync
echo ALL-DONE
poweroff -f
""" % (CARD, "\n".join(lines), CARD, CARD)
    rd = os.path.join(work, name + ".cpio")
    initramfs(rd, a, busybox, script)
    log = os.path.join(work, name + ".log")
    with open(log, "wb") as f:
        subprocess.run(["qemu-system-x86_64", "-m", "1024", "-nographic", "-no-reboot", "-nic", "none",
                        "-kernel", kernel, "-initrd", rd, "-append", "console=ttyS0 quiet panic=-1",
                        "-drive", "file=%s,format=raw,if=virtio" % img],
                       stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT, timeout=900)
    os.remove(rd)
    t = open(log, errors="replace").read()
    ok("RC=0" in t and "ALL-DONE" in t, "%s: the line ran without an error" % name, t[-400:])
    return t


def readback(img, out):
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    env = dict(os.environ, LC_ALL="C.UTF-8", MTOOLS_SKIP_CHECK="1")
    subprocess.run(["mcopy", "-s", "-n", "-i", img + "@@1048576", "::*", out], env=env, check=True)
    return tree(out)


def main():
    p = argparse.ArgumentParser()
    for o in ("--zip", "--vm", "--old", "--artpack", "--work"):
        p.add_argument(o)
    a = p.parse_args()
    ks = glob.glob((a.vm or "/nonexistent") + "/boot/vmlinuz-*")
    bb = (a.vm or "") + "/usr/bin/busybox"
    if not a.zip or not ks or not os.path.exists(bb) or not shutil.which("qemu-system-x86_64"):
        print("SKIP unziptest: needs --zip, --vm with a kernel and busybox, and qemu-system-x86_64")
        return 77
    work = a.work or "/tmp/unziptest.%d" % os.getpid()
    os.makedirs(work, exist_ok=True)
    sys.path.insert(0, FROG2000 + "/tools")
    import bundlecheck
    new = bundlecheck.read(a.zip)
    ok(not bundlecheck.check(new), "the zip holds Frog2000's own files only", bundlecheck.check(new)[:3])
    new = {n: hashlib.sha256(d).hexdigest() for n, d in new.items()}
    with zipfile.ZipFile(a.zip) as z:
        lines = readme_lines(z.read("README-Frog2000.txt").decode())
    root = work + "/card"
    shutil.rmtree(root, ignore_errors=True)
    user_card(root, a, random.Random(8))
    img = work + "/card.img"
    subprocess.run(["sh", FROG2000 + "/tools/mkimg.sh", "-o", img, "-s", "512M", root], check=True,
                   stdout=subprocess.DEVNULL, env=dict(os.environ, LC_ALL="C.UTF-8"))
    shutil.rmtree(root)
    img2 = work + "/card2.img"
    subprocess.run(["cp", "--sparse=always", img, img2], check=True)
    before = readback(img, root)
    low = {n.lower(): n for n in new}
    mine = {n: h for n, h in before.items() if n.lower() not in low}
    print("card: %d files, %d of them the user's; zip: %d files" % (len(before), len(mine), len(new)))
    ok(len(mine) > 1500, "the test card is full")
    unpack = "unzip -q root/Downloads/Frog2000-sdcard.zip -d root/Downloads/Frog2000-sdcard"
    runs = [("unzip", img, [lines[0], lines[2]]),
            ("cp", img2, ["(cd / && %s)" % unpack, lines[1].replace("-RX", "-R"), lines[2]])]
    for name, im, cmds in runs:
        run_vm(a, ks[0], bb, im, cmds, work, name)
        after = readback(im, root)
        lost = sorted(n for n in mine if n not in after)
        ok(not lost, "%s: none of the user's %d files is gone or renamed" % (name, len(mine)), lost[:3])
        ch = sorted(n for n in mine if n in after and after[n] != mine[n])
        ok(not ch, "%s: ... and all have the same content" % name, ch[:3])
        alow = {n.lower(): h for n, h in after.items()}
        ok(len(alow) == len(after) and all(alow.get(n.lower()) == h for n, h in new.items()),
           "%s: all %d files of the zip are on the card, each once" % (name, len(new)))
        ok(len(after) == len(mine) + len(new), "%s: nothing else is there" % name, len(after))
        r = subprocess.run([sys.executable, FROG2000 + "/tools/fatprobe.py", im, "/bios"], stdout=subprocess.PIPE)
        ok(r.returncode == 0, "%s: /bios is safe for the bootloader" % name, r.stdout.decode())
        print("      " + r.stdout.decode().strip())
        part = work + "/part.img"
        subprocess.run(["dd", "if=" + im, "of=" + part, "bs=1M", "skip=1", "conv=sparse", "status=none"], check=True)
        r = subprocess.run(["fsck.fat", "-n", part], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        ok(r.returncode == 0, "%s: fsck finds nothing" % name, r.stdout.decode()[-300:])
        os.remove(part)
        for n in new:   # the card ignores letter case, this file system does not
            for m in after:
                if m.lower() == n.lower() and m != n:
                    os.rename(root + "/" + m, root + "/" + n)
        for damage, want in ((False, "The card is complete"), (True, "Something is missing")):
            if damage:
                os.remove(root + "/system/cores/frog2000-quicknes")
            r = subprocess.run(["bash", "-c", lines[4].replace(CARD, root)], stdout=subprocess.PIPE)
            ok(r.stdout.decode().strip() == want, "%s: the check line says \"%s\"" % (name, want), r.stdout)
        shutil.rmtree(root)
        os.remove(im)
    if not a.work:
        shutil.rmtree(work)
    print("unziptest: %s" % ("%d FAILED" % len(FAILS) if FAILS else "PASS"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
