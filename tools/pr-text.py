#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pr-text.py: does a change touch only files that no card and no test needs?

  pr-text.py OLD NEW      exit 0: yes, every file that differs between the two commits is
                          one of them; 1: no, or not sure
  pr-text.py --remove     delete them all in this checkout; only on a machine of GitHub's checks

For such a change .github/workflows/check.yml leaves out the jobs "card", "saves",
"player" and "cores": they would build and try the same code again.  The job "tree" always runs.

That the list is right shows in every full run: these jobs first delete
these files and then build and test without them.  So whoever makes a script
read one of them gets a red check and has to take it out of the list.
A file that goes onto the card (README-Frog2000.txt, LICENSE) is never one of them.
"""
import os
import re
import subprocess
import sys

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FREE = [
    r"([a-z0-9_-]+/)*[A-Za-z0-9_-]+\.md",               # pages
    r"docs/images/[a-z0-9-]+\.png",                     # their pictures
    r"\.github/(ISSUE_TEMPLATE/[a-z_]+|PULL_REQUEST_TEMPLATE)\.md",    # the forms
    r"cores/snes-new/([a-z0-9-]+/)*[A-Za-z0-9_.-]+",    # the new Super NES core: not on the card yet
    r"cores/genesis-new/([a-z0-9-]+/)*[A-Za-z0-9_.-]+", # the new Genesis core: this one neither
]


def free(path):
    """Is this a file that neither a card nor a test needs?"""
    return any(re.fullmatch(rx, path) for rx in FREE)


def git(*args):
    return subprocess.run(("git", "-C", TOP) + args, check=True, capture_output=True).stdout.decode("utf-8", "backslashreplace")


def needed(raw):
    """The files of `git diff --raw -z --no-renames` for which the whole check has to run."""
    part = raw.split("\0")[:-1]
    out = []
    for info, path in zip(part[::2], part[1::2]):
        modes = info.lstrip(":").split()[:2]
        # only plain files, before and after; 000000: not there
        if not free(path) or not set(modes) <= {"100644", "100755", "000000"}:
            out.append(path)
    return out if part else ["(no file at all)"]


def main(argv):
    if argv == ["--remove"]:
        if os.environ.get("GITHUB_ACTIONS") != "true":
            print("pr-text.py: --remove deletes files, and this is not a machine of GitHub's checks", file=sys.stderr)
            return 2
        gone = [p for p in git("ls-files", "-z").split("\0") if free(p)]
        for p in gone:
            os.remove(os.path.join(TOP, p))
        print("pr-text.py: %d files deleted, the card and its tests must not need them" % len(gone))
        return 0
    if len(argv) != 2 or not all(re.fullmatch(r"[0-9a-f]{40,64}", x) for x in argv):
        print(__doc__, file=sys.stderr)
        return 2
    rest = needed(git("diff", "--raw", "-z", "--no-renames", *argv))
    for p in rest[:10]:
        print("needs all checks: %s" % ascii(p)[1:-1])
    print("pr-text.py: %s" % ("all checks" if rest else "only files that no card and no test needs"))
    return 1 if rest else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
