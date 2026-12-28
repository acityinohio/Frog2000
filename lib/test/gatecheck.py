# SPDX-License-Identifier: MIT
"""gatecheck.py: static checks behind lib/test/gates.sh.

  gatecheck.py cloexec FILE...                 every fd-creating call site
  gatecheck.py paddiff REF_PAD_C FROG_PAD_C    lifted keypad code vs sf2000-pad.c
  gatecheck.py keymap QEMU_C REF_PAD_C FROG_PAD_C FROG_PAD_H T_PAD_C
  gatecheck.py writer ARCH OBJDUMP OBJ EXPECT_CLONE_FLAGS
                                               frog_ab writer/trampoline/clone
Exit status 0 when the check passes; everything printed is evidence.
"""
import difflib
import re
import subprocess
import sys


def strip_comments(src):
    """Blank C comments (keeping line numbers); strings are kept."""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n and src[j] != c:
                j += 2 if src[j] == "\\" else 1
            out.append(src[i:j + 1])
            i = j + 1
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", src[i:j]))
            i = j
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def call_args(src, open_paren):
    depth, i = 0, open_paren
    while i < len(src):
        if src[i] == "(":
            depth += 1
        elif src[i] == ")":
            depth -= 1
            if depth == 0:
                return src[open_paren + 1:i]
        elif src[i] == '"':
            i += 1
            while src[i] != '"':
                i += 2 if src[i] == "\\" else 1
        i += 1
    return src[open_paren + 1:]


FD_CALLS = (
    "open|open64|openat|openat64|creat|creat64|fopen|fopen64|freopen|fdopen|"
    "pipe|pipe2|socket|socketpair|accept|accept4|dup|dup2|dup3|fcntl|opendir|"
    "fdopendir|eventfd|memfd_create|inotify_init|inotify_init1|epoll_create|"
    "epoll_create1|timerfd_create|signalfd|mkstemp|mkostemp|tmpfile|"
    r"ab_sys\d"
)


def verdict(name, args):
    flat = " ".join(args.split())
    if name in ("open", "open64", "openat", "openat64"):
        return "O_CLOEXEC" in flat
    if name in ("fopen", "fopen64", "freopen"):
        # The toolchain's uClibc-ng is built without
        # __UCLIBC_HAS_FOPEN_CLOSEEXEC_MODE__: "e" is ignored, so stdio
        # opens are never close-on-exec on the device.
        return False
    if name in ("pipe2", "dup3", "mkostemp", "accept4", "inotify_init1",
                "epoll_create1", "memfd_create"):
        return "CLOEXEC" in flat
    if name in ("socket", "socketpair", "eventfd", "timerfd_create", "signalfd"):
        return "CLOEXEC" in flat
    if name == "fcntl":
        return "F_DUPFD" not in flat or "F_DUPFD_CLOEXEC" in flat
    if name in ("opendir", "fdopendir"):
        return True  # libc opens with O_CLOEXEC (checked from libc.a by gates.sh)
    if name.startswith("ab_sys"):
        return "AB_NR_OPENAT" not in flat or "O_CLOEXEC" in flat
    return False  # creat, pipe, dup, dup2, mkstemp, tmpfile, accept, ...


def cmd_cloexec(files):
    pat = re.compile(r"(?<![\w.>])(" + FD_CALLS + r")\s*\(")
    sites = bad = 0
    for path in files:
        src = strip_comments(open(path, encoding="utf-8", errors="replace").read())
        for m in pat.finditer(src):
            name = m.group(1)
            args = call_args(src, m.end() - 1)
            if name == "fcntl" and "F_DUPFD" not in args:
                continue
            if name.startswith("ab_sys") and "AB_NR_OPENAT" not in args:
                continue
            line = src.count("\n", 0, m.start()) + 1
            ok = verdict(name, args)
            sites += 1
            bad += 0 if ok else 1
            print("%-4s %s:%d: %s(%s)" % ("ok" if ok else "BAD", path, line, name,
                                         " ".join(args.split())[:110]))
    print("cloexec: %d fd-creating call sites, %d without O_CLOEXEC" % (sites, bad))
    return 0 if sites and not bad else 1


def extract_func(src, name, which=0):
    pat = re.compile(r"^static[^\n;{]*\b" + name + r"\s*\([^)]*\)\s*\n\{", re.M)
    found = list(pat.finditer(src))
    if len(found) <= which:
        return None, -1
    m = found[which]
    i, depth = src.index("{", m.start()), 0
    while True:
        if src[i] == "{":
            depth += 1
        elif src[i] == "}":
            depth -= 1
            if depth == 0:
                return src[m.start():i + 1], m.start()
        i += 1


LIFTED = ["delay_spins", "mmio_read32", "mmio_write32", "mmio_write8", "pinmux_l_gpio",
          "gpio_l_configure", "gpio_l_set", "gpio_l_get", "scan_sf2000"]
CONSTS = ["SYSIO_BASE_PHYS", "KSEG1ADDR", "PINMUX_L_OFF", "GPIO_L_IN_OFF", "GPIO_L_OUT_OFF",
          "GPIO_L_DIR_OFF", "PIN_L23", "PIN_L24", "KEY_SHIFTER_LOAD_SPINS",
          "KEY_SHIFTER_SETTLE_SPINS", "KEY_SHIFTER_CLOCK_LOW_SPINS",
          "KEY_SHIFTER_CLOCK_HIGH_SPINS", "NORMAL_DEBOUNCE_SCANS"]


def defines(src):
    d = {}
    for m in re.finditer(r"^#define\s+(\w+)(\([^)]*\))?\s+(.*)$", src, re.M):
        d.setdefault(m.group(1), ((m.group(2) or "") + " " + m.group(3)).strip())
    return d


def statements(body):
    body = strip_comments(body)
    body = body.replace("scan_buttons(profile)", "scan_sf2000()")
    return [" ".join(s.split()) for s in re.split(r"[;{}]", body) if s.strip()]


def cmd_paddiff(ref_path, ours_path):
    ref = open(ref_path, encoding="utf-8").read()
    ours = open(ours_path, encoding="utf-8").read()
    rc = 0
    dev_lo = ours.index("#ifndef FROG_HOST")
    dev_hi = ours.index("#else", dev_lo)
    for name in LIFTED:
        a, _ = extract_func(ref, name)
        b, pos = extract_func(ours, name)
        if a is None or b is None:
            print("MISSING %s (ref=%s ours=%s)" % (name, a is not None, b is not None))
            rc = 1
            continue
        if not dev_lo < pos < dev_hi:
            print("NOT IN DEVICE BUILD %s" % name)
            rc = 1
        diff = list(difflib.unified_diff(a.splitlines(), b.splitlines(),
                                         "sf2000-pad.c:" + name, "frog_pad.c:" + name, lineterm=""))
        print("%-18s %3d lines  %s" % (name, a.count("\n") + 1, "identical" if not diff else "DIFFERS"))
        if diff:
            print("\n".join(diff))
            rc = 1
    dr, do = defines(ref), defines(ours)
    print("\nconstants:")
    for k in CONSTS:
        same = dr.get(k) == do.get(k)
        print("  %-30s ref=%-50s ours=%-50s %s" % (k, dr.get(k), do.get(k), "same" if same else "DIFF"))
        if not same:
            rc = 1
    print("\nsysio (the one intended difference: no /dev/mem mapping, userspace is in kernel mode):")
    print("  ref : #define sysio " + dr.get("sysio", "?"))
    print("  ours: #define sysio " + do.get("sysio", "?"))
    # Debounce: the reference main loop's normal-poll path, statement by statement.
    s = ref.index("uint32_t raw = scan_buttons(profile);")
    e = ref.index("log_button_state(state);", s)
    ref_loop = ref[s:e]
    m = re.search(r"^uint32_t frog_pad_scan\(void\)\n\{.*?^\}", ours, re.M | re.S)
    our_fn = m.group(0)
    print("\ndebounce, sf2000-pad.c main loop:\n" + ref_loop)
    print("debounce, frog_pad.c frog_pad_scan():\n" + our_fn)
    want = [
        "uint32_t raw = scan_sf2000()", "if (raw == raw_prev)", "if (raw_count < 3) raw_count++",
        "else", "raw_prev = raw", "raw_count = 0", "confirmed = scan_sf2000()",
        "if (confirmed == raw) raw_count = NORMAL_DEBOUNCE_SCANS", "else", "raw = confirmed",
        "raw_prev = confirmed", "state = raw",
    ]
    for label, body in (("ref", ref_loop), ("ours", our_fn)):
        st = statements(body)
        joined = "\n".join(st)
        pos, ok = 0, True
        for w in want:
            k = joined.find(w, pos)
            if k < 0:
                print("debounce %s: missing/out of order: %s" % (label, w))
                ok = False
                break
            pos = k + len(w)
        print("debounce %s: %s" % (label, "statement sequence matches" if ok else "MISMATCH"))
        rc |= 0 if ok else 1
    cond = re.search(r"raw_count >= NORMAL_DEBOUNCE_SCANS && raw != state", our_fn)
    print("debounce ours: emit condition 'raw_count >= NORMAL_DEBOUNCE_SCANS && raw != state' %s"
          % ("present" if cond else "MISSING"))
    rc |= 0 if cond else 1
    print("paddiff: %s" % ("PASS" if rc == 0 else "FAIL"))
    return rc


def cmd_keymap(qemu_c, ref_c, ours_c, ours_h, t_pad_c):
    q = open(qemu_c, encoding="utf-8").read()
    em = re.search(r"enum\s*\{\s*SF2000_KEY_R\s*=\s*0,(.*?)\};", q, re.S)
    qnames = ["R"] + re.findall(r"SF2000_KEY_(\w+)", em.group(1))
    qcodes = dict((b, a) for a, b in re.findall(r"\{\s*Q_KEY_CODE_(\w+),\s*BIT\(SF2000_KEY_(\w+)\)\s*\}", q))
    ref = open(ref_c, encoding="utf-8").read()
    rb = re.search(r"static const struct button_def buttons\[\] = \{(.*?)\};", ref, re.S)
    rnames = re.findall(r'\{\s*"(\w+)",\s*(\w+)\s*\}', rb.group(1))
    ours = open(ours_c, encoding="utf-8").read()
    ob = re.search(r"static const struct button_def buttons\[\] = \{(.*?)\};", ours, re.S)
    onames = re.findall(r'\{\s*"(\w+)",\s*(\w+)\s*\}', ob.group(1))
    hdr = open(ours_h, encoding="utf-8").read()
    bits = dict((n, int(b)) for n, b in re.findall(r"#define FROG_BTN_(\w+)\s+\(1u << (\d+)\)", hdr))
    tp = open(t_pad_c, encoding="utf-8").read()
    tm = re.search(r"qemu_order\[12\] = \{(.*?)\};", tp, re.S)
    tnames = re.findall(r"FROG_BTN_(\w+)", tm.group(1))
    rc = 0
    print("raw  QEMU enum        qcode      sf2000-pad.c        frog_pad.c buttons[]      FROG_BTN bit  t_pad qemu_order")
    for i in range(max(len(qnames), len(rnames), len(onames))):
        qn = qnames[i] if i < len(qnames) else "?"
        rn = rnames[i] if i < len(rnames) else ("?", "?")
        on = onames[i] if i < len(onames) else ("?", "?")
        tn = tnames[i] if i < len(tnames) else "?"
        ok = (qn == rn[0] == on[0] == tn and on[1] == "FROG_BTN_" + qn and qn in bits)
        rc |= 0 if ok else 1
        print("%3d  SF2000_KEY_%-7s %-10s %-6s %-12s %-6s %-18s %-4s        %-6s %s" % (
            i, qn, qcodes.get(qn, "?"), rn[0], rn[1], on[0], on[1],
            bits.get(qn, "?"), tn, "ok" if ok else "MISMATCH"))
    if not (len(qnames) == len(rnames) == len(onames) == len(tnames) == 12):
        print("count mismatch: qemu=%d ref=%d ours=%d test=%d" % (len(qnames), len(rnames), len(onames), len(tnames)))
        rc = 1
    if sorted(bits.values()) != list(range(12)):
        print("FROG_BTN_* bits are not a permutation of 0..11: %s" % bits)
        rc = 1
    if set(qcodes) != set(qnames):
        print("QEMU key map does not cover every SF2000_KEY_*")
        rc = 1
    print("keymap: %s" % ("PASS" if rc == 0 else "FAIL"))
    return rc


def disasm(objdump, obj, sym):
    out = subprocess.run([objdump, "-dr", "--disassemble=" + sym, obj], check=True,
                         capture_output=True, text=True).stdout
    insns, relocs, cur = [], [], None
    started = False
    for line in out.splitlines():
        if re.match(r"^[0-9a-f]+ <%s>:" % re.escape(sym), line):
            started = True
            continue
        if not started:
            continue
        m = re.match(r"^\s*([0-9a-f]+):\t([0-9a-f ]+?)\s*\t(\S+)\s*(.*)$", line)
        if m:
            cur = {"addr": int(m.group(1), 16), "mn": m.group(3), "ops": m.group(4).strip(),
                   "reloc": None, "text": line.strip()}
            insns.append(cur)
            continue
        r = re.match(r"^\s*[0-9a-f]+: (R_\S+)\s+(\S+)", line)
        if r and cur is not None:
            relocs.append((cur["addr"], r.group(1), r.group(2)))
            cur["reloc"] = (r.group(1), r.group(2))
    return out, insns, relocs


MIPS_CALLS = {"jal", "jalr", "jalr.hb", "bal", "bgezal", "bltzal", "bgezall", "bltzall", "jalx"}


MIPS_NOWRITE = re.compile(r"^(s[bhw]|swl|swr|sdc1|swc1|b\w*|j|jr|jr\.hb|nop|syscall|break|sync|t\w+|cache|pref)$")


def mips_syscalls(insns):
    """Syscall number (v0) at each syscall, by forward constant tracking
    (li/addiu from zero, move copies; any other write forgets)."""
    nrs, regs = [], {}
    for ins in insns:
        mn, ops = ins["mn"], ins["ops"].split(",")
        if mn == "syscall":
            nrs.append(regs.get("v0"))
            continue
        if mn == "li" and len(ops) == 2:
            regs[ops[0]] = int(ops[1], 0)
        elif mn in ("addiu", "ori") and len(ops) == 3 and ops[1] == "zero":
            regs[ops[0]] = int(ops[2], 0)
        elif mn == "move" and len(ops) == 2:
            if ops[1] in regs:
                regs[ops[0]] = regs[ops[1]]
            else:
                regs.pop(ops[0], None)
        elif not MIPS_NOWRITE.match(mn) and ops and ops[0]:
            regs.pop(ops[0], None)
    return nrs


X86_REG = re.compile(r"^%(?:([re]?)([abcd])[xl]|([re]?)(si|di|bp|sp)l?|(r\d+)[dwb]?)$")


def x86_reg(op):
    m = X86_REG.match(op)
    if not m:
        return None
    if m.group(2):
        return "r" + m.group(2) + "x"
    if m.group(4):
        return "r" + m.group(4)
    return m.group(5)


def x86_syscalls(insns):
    """rax at each syscall, by forward constant tracking (mov $imm and
    register copies; any other write to a register forgets it)."""
    nrs, regs = [], {}
    for ins in insns:
        mn = ins["mn"]
        ops = [o.strip() for o in re.sub(r"\s+#.*$", "", ins["ops"]).split(",")] if ins["ops"] else []
        if mn == "syscall":
            nrs.append(regs.get("rax"))
            regs.pop("rcx", None)
            regs.pop("r11", None)
            regs.pop("rax", None)
            continue
        if not ops:
            continue
        dst = x86_reg(ops[-1])
        if mn in ("mov", "movl", "movq") and len(ops) == 2 and dst:
            if ops[0].startswith("$"):
                regs[dst] = int(ops[0][1:], 0)
                continue
            src = x86_reg(ops[0])
            if src and src in regs:
                regs[dst] = regs[src]
                continue
        if mn.startswith(("cmp", "test", "push", "j", "call", "ret", "endbr", "nop", "ud2")):
            continue
        if dst:
            regs.pop(dst, None)
        if mn.startswith(("xor", "sub")) and len(ops) == 2 and ops[0] == ops[1] and dst:
            regs[dst] = 0
    return nrs


def cmd_writer(arch, objdump, obj, expect):
    expect = sorted(int(x, 0) for x in expect.split(","))
    rc = 0
    mips = arch.startswith("mips")
    if mips:
        required, first = {4436, 4288, 4201, 4152, 4006, 4118, 4289, 4295, 4294}, 4436
        # 4294: the unfinished file of a full card (and the crash simulation);
        # the FROG_HOST builds wait for a test's hold file
        allowed = required | (set() if arch == "mips-device" else {4166})
        tramp_nrs, enter = {4120, 4246}, 4120
    else:
        required, first = {436, 257, 18, 75, 3, 74, 258, 264}, 436
        # The host build has loops whose number sits in a register this scan
        # loses (None); the device's object is checked without.
        allowed = required | {263, 35, None}
        tramp_nrs, enter = {56, 231}, 56
    names = {4166: "nanosleep", 35: "nanosleep", 4118: "fsync", 4289: "mkdirat", 4294: "unlinkat", 4295: "renameat",
             74: "fsync", 258: "mkdirat", 263: "unlinkat", 264: "renameat", 4436: "close_range", 4006: "close", 4288: "openat", 4201: "pwrite64", 4152: "fdatasync",
             436: "close_range", 3: "close", 257: "openat", 18: "pwrite64", 75: "fdatasync",
             4120: "clone", 4246: "exit_group", 56: "clone", 231: "exit_group"}

    out, insns, relocs = disasm(objdump, obj, "frog_ab_writer")
    print(out)
    calls = [i for i in insns if (i["mn"] in MIPS_CALLS if mips else i["mn"].startswith("call"))]
    nrs = mips_syscalls(insns) if mips else x86_syscalls(insns)
    print("frog_ab_writer: %d instructions, %d call instructions, %d relocations, %d syscalls"
          % (len(insns), len(calls), len(relocs), len(nrs)))
    print("  syscall numbers in program order: %s" % ", ".join("%s(%s)" % (n, names.get(n, "?")) for n in nrs))
    if not insns or calls or relocs:
        print("  FAIL: the writer must have no calls and no relocations (no libc, no GOT)")
        rc = 1
    if not nrs or set(nrs) - allowed or required - set(nrs):
        print("  FAIL: syscall set %s, allowed %s, required %s" % (sorted(set(nrs), key=str), sorted(allowed), sorted(required)))
        rc = 1
    if nrs and nrs[0] != first:
        print("  FAIL: first syscall is not close_range")
        rc = 1

    out, insns, relocs = disasm(objdump, obj, "frog_ab_clone_raw")
    print(out)
    nrs = mips_syscalls(insns) if mips else x86_syscalls(insns)
    if mips:
        icalls = [i for i in insns if i["mn"] in MIPS_CALLS]
    else:
        icalls = [i for i in insns if i["mn"].startswith("call")]
    print("frog_ab_clone_raw: syscalls %s, %d call instruction(s) (the child's call of fn), %d relocations"
          % (", ".join("%s(%s)" % (n, names.get(n, "?")) for n in nrs), len(icalls), len(relocs)))
    if set(nrs) != tramp_nrs or nrs[0] != enter or len(icalls) != 1 or relocs:
        print("  FAIL: trampoline must be clone + exit_group with one indirect call and no relocations")
        rc = 1

    out, insns, relocs = disasm(objdump, obj, "write_async")
    sites = []
    for k, ins in enumerate(insns):
        if not (ins["reloc"] and ins["reloc"][1].startswith("frog_ab_clone_raw")):
            continue
        if mips and ins["reloc"][0] != "R_MIPS_JALR":
            continue
        val = None
        if mips:
            # o32: the delay slot executes before the callee; else the last li a0 before.
            cand = [insns[k + 1]] if k + 1 < len(insns) else []
            cand += list(reversed(insns[:k]))
            for c in cand:
                mm = re.match(r"a0,(?:zero,)?(-?\d+)$", c["ops"]) if c["mn"] in ("li", "addiu") else None
                if mm:
                    val = int(mm.group(1))
                    break
                if c["ops"].startswith("a0,"):
                    break
        else:
            for c in reversed(insns[:k]):
                mm = re.match(r"\$0x([0-9a-f]+),%edi$", c["ops"]) if c["mn"] == "mov" else None
                if mm:
                    val = int(mm.group(1), 16)
                    break
                if c["ops"].endswith(",%edi") or c["ops"].endswith("%edi,%edi"):
                    break
        sites.append((ins["addr"], val))
    unannotated = [i for i in insns if mips and i["mn"] in MIPS_CALLS and not i["reloc"]]
    print("frog_ab.c write_async: clone call sites (addr, flags): %s"
          % ", ".join("0x%x:%s" % (a, "0x%x" % v if v is not None else "?") for a, v in sites))
    for i in unannotated:
        win = insns[max(0, insns.index(i) - 3):insns.index(i) + 2]
        print("  unannotated call at 0x%x (fallback path), context:\n    %s"
              % (i["addr"], "\n    ".join(w["text"] for w in win)))
    flags = sorted(v for _, v in sites if v is not None)
    if mips and unannotated:
        for i in unannotated:
            j = insns.index(i)
            for c in insns[max(0, j - 3):j + 2]:
                mm = re.match(r"a0,(?:zero,)?(-?\d+)$", c["ops"]) if c["mn"] in ("li", "addiu") else None
                if mm:
                    flags.append(int(mm.group(1)))
        flags.sort()
    print("  flags found: %s, expected: %s" % ([hex(f) for f in flags], [hex(f) for f in expect]))
    shared = [f for f in flags if f & (0x400 | 0x200 | 0x800 | 0x10000 | 0x4000)]
    if flags != expect or shared:
        print("  FAIL: clone flags differ from the expected set or include CLONE_FILES/FS/SIGHAND/THREAD/VFORK")
        rc = 1
    print("writer(%s): %s" % (arch, "PASS" if rc == 0 else "FAIL"))
    return rc


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    cmd, args = argv[1], argv[2:]
    if cmd == "cloexec":
        return cmd_cloexec(args)
    if cmd == "paddiff" and len(args) == 2:
        return cmd_paddiff(*args)
    if cmd == "keymap" and len(args) == 5:
        return cmd_keymap(*args)
    if cmd == "writer" and len(args) == 4:
        return cmd_writer(*args)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
