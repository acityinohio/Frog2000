#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/verify_mut.py [NAME...]

The launcher verifier's own mutation checks (independent of mutations.py's
list): each mutation breaks one docs/design.md §5 rule in a private copy of the
sources, the copy is built like mutations.py builds its mutants (host
FROG_HOST launcher against $OUT/launcher/fx/lib), and the named run.py
test must FAIL.  Logs in $OUT/launcher/vmut/<name>/.
"""
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mutations as M  # noqa: E402

MUTS = [
    ("toast_1s", "launcher.h", "#define L_TOAST_US 2000000u", "#define L_TOAST_US 1000000u", ["toasts"]),
    ("always_dirty", "main.c", "\t\tupdate();\n\t\tdraw();", "\t\tupdate();\n\t\tL.dirty |= D_ALL;\n\t\tdraw();",
     ["systems"]),
    ("uidat_index_only", "main.c", "\tif (want[0] || hash) {", "\tif (0 && want[0]) {", ["persist"]),
    ("prefetch_burst", "main.c", "\t\tif (i == L.sel)\n\t\t\tL.dirty |= D_ART;\n\t\treturn 1;\n",
     "\t\tif (i == L.sel)\n\t\t\tL.dirty |= D_ART;\n", ["art"]),
    ("art_folder_case", "games.c", 'strcasecmp(name, "art") == 0', 'strcmp(name, "art") == 0', ["artshots"]),
    ("no_loading_present", "main.c", "\tui_loading(&cv, title, name);\n\tpresent_rows(0, FROG_SCREEN_H);\n",
     "\tui_loading(&cv, title, name);\n", ["launch"]),
    ("batt_seed_zero", "main.c", '"--batt=%u", (unsigned)frog_batt_seed(&L.batt)', '"--batt=%u", 0u', ["launch"]),
    ("sdfail_ignored", "main.c", "\tif (access(L_SD_FAIL_FLAG, F_OK) == 0) {", "\tif (0) {", ["screens"]),
]


def main():
    want = sys.argv[1:]
    base = os.path.join(M.D, "vmut")
    os.makedirs(base, exist_ok=True)
    caught = total = 0
    for name, fname, old, new, tests in MUTS:
        if want and name not in want:
            continue
        total += 1
        mdir = os.path.join(base, name)
        if os.path.isdir(mdir):
            shutil.rmtree(mdir)
        os.makedirs(mdir)
        for f in os.listdir(M.SRC):
            if f.endswith((".c", ".h")):
                shutil.copy(os.path.join(M.SRC, f), mdir)
        p = os.path.join(mdir, fname)
        text = open(p).read()
        if text.count(old) != 1:
            print("mutation %s: BROKEN (pattern found %d times)" % (name, text.count(old)))
            continue
        open(p, "w").write(text.replace(old, new))
        exe = M.build(mdir)
        if not exe:
            print("mutation %s: BROKEN (does not build)" % name)
            continue
        r = subprocess.run([sys.executable, os.path.join(HERE, "run.py"), "--mode", "host", "--mutant",
                            "--launcher", exe] + tests, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        out = r.stdout.decode("utf-8", "replace")
        open(os.path.join(mdir, "run.log"), "w").write(out)
        fails = [ln[7:].strip() for ln in out.splitlines() if ln.startswith("  FAIL ")]
        v = "CAUGHT" if r.returncode and fails else "SURVIVED"
        caught += v == "CAUGHT"
        print("mutation %s: %s (%s) %s" % (name, v, ",".join(tests), fails[0][:200] if fails else ""))
    print("verify_mut: %d/%d caught" % (caught, total))
    sys.exit(0 if caught == total and total else 1)


if __name__ == "__main__":
    main()
