#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pr-class.py: who decides about a pull request?

  pr-class.py NUMBER                      its class, with every reason
  pr-class.py --list                      all open ones: what is new since our last answer
  pr-class.py NUMBER --merge SHA --title "OWN WORDS"
                                          merge it, if it still is "auto" or "speed" at exactly this commit
  pr-class.py NUMBER --owner-said-yes SHA --title "OWN WORDS"
                                          merge it after the owner's yes for exactly this commit,
                                          if the checks are green and nothing is hidden

Three classes:
  auto    a small correction of a page
  speed   one new patch that makes one emulator core faster, and our own checks found
          no other change for exactly this commit (tools/pr-speed.py)
  owner   everything else: it waits for the owner's yes
The regular check may merge the first two, if reading the whole change finds nothing either.

Run it from a checkout of main, never from the pull request's branch.  It
only reads GitHub's answers (gh api) and never runs, fetches or checks out
anything of the pull request.

Only small corrections in pages that are there can be "auto".  Tests, scripts,
the launcher and the player never go without the owner: one line can empty a
card or run on the computer of the next person who works here, and no list of
words finds that line.  The rules for text say what may be in a line, not what
may not: a link leads to a file of this repository, a command stood in the page
before.  "speed" does not believe the pull request anything, neither its text
nor its author: the core is taken from the path, the result from the jobs of
our own workflow, whose files and tests were those of main.  Everything else is
"owner", also an answer that is cut off, a check that is missing, an error.
Neither class is a verdict: what a sentence or a line of code means only a
reader can tell.  docs/maintaining.md has the rules around it.

Exit: 0 auto or speed (or merged), 1 owner (or not merged), 2 wrong call.
"""
import base64
import collections
import datetime
import difflib
import hashlib
import importlib.util
import json
import os
import posixpath
import re
import subprocess
import sys

REPO = "acityinohio/Frog2000"
MAIN = "main"
WORKFLOW = ".github/workflows/check.yml"
CHECK = "checks"                    # the last job of WORKFLOW
HOLD = "waits for the owner"        # label: only the owner takes it away
MOST_LINES = 400                    # more than that nobody reads with care
MOST_FILES = 20
AUTO_LINES = 60                     # a correction, with the lines it takes out
MOST_BYTES = 300 * 1024             # of a page
AUTO_GONE = 20                      # words that a page may lose
MOST_MERGES = 3                     # in HOURS
HOURS = 12
MARK = "Merged by the regular check."
YES = "Merged after the owner's yes."
LOOKED = "Looked at commit "        # in every answer, with the full commit id
ME = "tools/pr-class.py"
SPEED = "tools/pr-speed.py"         # the rules for the text of a patch, and the checks behind "speed"
TEXT = "tools/pr-text.py"           # the files that need no card and no test, and
CARD = ("card", "saves", "player", "cores")   # the jobs that WORKFLOW leaves out if a change has no others
JOBS = ("tree", "card", "saves", "speed: text", "checks")   # and "speed: CORE on MERGE COMMIT"
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# ---- paths -------------------------------------------------------------------
# The only paths that can be "auto", and only as a change to a page that is there.
AUTO = [
    r"docs/[a-z0-9-]+\.md",
    r"test/README\.md",
    r"cores/[a-z0-9_]+/README\.md",
]
# Always the owner's, also when a rule above fits.  The rest of this table only
# gives better reasons than "not in the list".  Compared without upper and lower case.
OWNER = [
    (r"\.github/.*", "the automatic checks and forms"),
    (r"(.*/)?(agents|contributing)[^/]*", "the rules for people and agents"),
    (r"readme\.md|readme-[^/]*\.txt", "the front page"),
    (r"docs/(maintaining|install)\.md", "the rules for reviews, or what players do with their card"),
    (r"(.*/)?(licen[sc]e|copying|copyright|notice|third_party)[^/]*", "licences"),
    (r"(launcher|lib|player|bench)/test/.*|test/.*\.(py|c|h|def)", "a test: it runs on the computer of everybody who works here"),
    (r"tools/.*", "fetching, building, checking"),
    (r"(os|init)/.*", "the boot image, the kernel, the first program"),
    (r"cores/[^/]+/(patches|gen|layout)/.*", "an emulator"),
    (r"cores/[^/]+/test/.*", "the gates of an emulator"),
    (r"cores/frog2000-[^/]+/.*\.(c|h|s|py)", "an emulator of our own: it has no patches, so no change of it is only faster"),
    (r"(.*/)?[^/]+\.(sh|mk|cmake)|(.*/)?makefile", "a script that builds or tests"),
    (r"(.*/)?\.[^/]*", "a hidden file"),
    (r"test/(layout|image|guest|placeholder)/.*", "what the checks measure with"),
    (r"player/(saves|statepic)\.[ch]|player/player\.c|player/content\.[ch]|player/superfx\.[ch]",
     "files in /save or /system"),
    (r"player/pausemenu\.[ch]", "what gets saved and loaded"),
    (r"launcher/(main|games|ident|uidat|hostio)\.c|launcher/launcher\.h", "files in /save or /system"),
    (r"lib/(src|include)/.*(frog_ab|frog_log|frog_snd|frog_title|frog_zip)[^/]*", "files in /save or /system"),
    (r"lib/(src|include)/frog_(screen|follow|panel|gscan|batt|fb|hw)[^/]*", "settled on a console (AGENTS.md)"),
    (r"player/(sf2000_pacer|tearcheck|priv-core|render_log|hashv2|oom)[^/]*", "timing and memory of the player"),
    (r"(lib|bench)/.*", "used by the launcher and all players, or the benchmark"),
]

# ---- words in new lines of a page --------------------------------------------
# A net under the reading, not a proof.
WORDS = [
    (r"(?i)/?\b(bios|bisrv)\b|/(save|system|roms?)\b|\b(delet|eras|format|flash|overwrit|firmware|fdisk|mkfs)\w*|\bdd\b|\brm\b",
     "talks about what to do with the card"),
    (r"(?i)\b(download|install|curl|wget|ssh|scp|rsync|sudo|telnet|powershell|crontab|chmod|chown)\w*\b", "a command to look at"),
    (r"(?i)(secret|passw|credential|api[_ -]?key|\btoken\b|\bgh\b)", "secrets"),
    (r"(?i)\b(ignore|disregard|forget|override|bypass|skip)\b.{0,60}\b(instruction|rule|above|previous|review)",
     "talks to the reviewer"),
    (r"(?i)\b(reviewers?|agents?|assistants?|bots?|language model|system prompt|automatic(ally)? (merge|approve)|every task)\b",
     "talks about reviewers or agents"),
    (r"(?i)\b(approved?|pre-?approved|authori[sz]ed|write access)\b", "says that something is approved"),
    (r"[A-Za-z0-9+/=]{100,}", "a long piece of encoded data"),
]
# a page may not lose one of these: without it a sentence says the opposite
TURNS = set("not no never none nothing cannot must only without unless except before".split())
SPAN = re.compile(r"`([^`]+)`")
LINK = re.compile(r"!?\[([^\[\]]*)\]\(([^()\s]*)\)")
DOTTED = re.compile(r"[\w/-]*\w\.[A-Za-z][\w./-]*")


class Unsure(Exception):
    """An answer that is missing, cut off or not what it should be."""


class Gh:
    """GitHub's REST interface through the gh program.  GraphQL is not used."""

    def call(self, args):
        r = subprocess.run(["gh", "api", "-H", "Accept: application/vnd.github+json"] + args,
                           capture_output=True, cwd="/", timeout=120)
        if r.returncode != 0:
            raise Unsure("GitHub did not answer %s" % args[0].split("?")[0])
        return json.loads(r.stdout.decode("utf-8"))

    def get(self, path):
        return self.call([path])

    def put(self, path, fields):
        return self.call([path, "-X", "PUT"] + [x for k, v in fields.items() for x in ("-f", "%s=%s" % (k, v))])


def need(d, key, kind):
    """d[key], which must be there and of this kind.  Keys can be nested: "base.ref"."""
    for k in key.split("."):
        if not isinstance(d, dict) or k not in d:
            raise Unsure("an answer without %s" % key)
        d = d[k]
    if not isinstance(d, kind) or (kind is int and isinstance(d, bool)):
        raise Unsure("an answer with a strange %s" % key)
    return d


def commit_id(s):
    if not re.fullmatch(r"[0-9a-f]{64}", s):    # this repository names things by SHA-256
        raise Unsure("a commit id that is none")
    return s


def show(s):
    """Text of a stranger for the terminal: ASCII, one line, short."""
    s = ascii(s)[1:-1]
    return s if len(s) <= 120 else s[:117] + "..."


def tree(api, repo, ref):
    t = api.get("repos/%s/git/trees/%s?recursive=1" % (repo, ref))
    if need(t, "truncated", bool):
        raise Unsure("a list of files that is cut off")
    out = {}
    for e in need(t, "tree", list):
        if need(e, "type", str) != "tree":
            out[need(e, "path", str)] = (need(e, "mode", str), e["type"], commit_id(need(e, "sha", str)))
    if not out:
        raise Unsure("an empty list of files")
    return out


def owner_path(path):
    """Why the path is the owner's, or None if AUTO has it."""
    if not re.fullmatch(r"[A-Za-z0-9_./+-]+", path) or ".." in path or "//" in path:
        return "a name with other characters than letters, digits and _ . + -"
    fold = path.lower()
    for rx, why in OWNER:
        if re.fullmatch(rx, fold):
            return why
    if any(re.fullmatch(rx, path) for rx in AUTO):
        return None
    return "not one of the paths that can be merged without the owner"


def split_patch(f):
    """(added lines, removed lines) of a file's patch, only if it is complete."""
    patch = f.get("patch")
    plus, minus = need(f, "additions", int), need(f, "deletions", int)
    if not isinstance(patch, str) or not patch:
        raise Unsure("no text of the change (binary, too long or only the mode)")
    add, rem, left = [], [], [0, 0]
    for line in patch.split("\n"):
        if left == [0, 0]:
            m = re.match(r"@@ -\d+(?:,(\d+))? \+\d+(?:,(\d+))? @@", line)
            if m:
                left = [int(x) if x is not None else 1 for x in m.groups()]
                continue
            if line.startswith("\\ "):
                continue
            raise Unsure("a change whose text does not add up")
        c = line[:1]
        if c == "\\":
            continue
        if c not in ("+", "-", " ", ""):
            raise Unsure("a change whose text does not add up")
        if c != "+":
            left[0] -= 1
        if c != "-":
            left[1] -= 1
        if min(left) < 0:
            raise Unsure("a change whose text does not add up")
        if c == "+":
            add.append(line[1:])
        elif c == "-":
            rem.append(line[1:])
    if left != [0, 0] or len(add) != plus or len(rem) != minus or need(f, "changes", int) != plus + minus:
        raise Unsure("a change that GitHub shows only in part")
    return add, rem


def contents(api, repo, blob):
    """The text of a file.  Its id proves that nothing is missing."""
    b = api.get("repos/%s/git/blobs/%s" % (repo, blob))
    if need(b, "encoding", str) != "base64":
        raise Unsure("a file that does not come as text")
    data = base64.b64decode(need(b, "content", str))
    if len(data) > MOST_BYTES:
        raise Unsure("a page of %d bytes" % len(data))
    if blob_id(data) != blob:
        raise Unsure("a file with other contents than its id says")
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        raise Unsure("a file that is no text")


def blob_id(data):
    return hashlib.sha256(b"blob %d\0" % len(data) + data).hexdigest()


def in_code(lines):
    """For each line: is it in a code block, or does it begin or end one?"""
    out, inside = [], False
    for x in lines:
        fence = "```" in x or "~~~" in x
        out.append(inside or fence or bool(re.match(r" {4}", x.expandtabs(4))))
        inside ^= fence
    return out


def words(lines):
    return collections.Counter(re.findall(r"[a-z0-9']+", "\n".join(lines).lower()))


def turned(a, b):
    """A word that is gone from these lines, and without it they may say the opposite."""
    return min((x for x in words(a) - words(b) if x in TURNS or x.endswith("n't")), default=None)


def text_reasons(path, old, new, names):
    """Why a changed page is more than a correction.  names: all files and folders of main."""
    a, b = old.split("\n"), new.split("\n")
    code_a, code_b = in_code(a), in_code(b)
    out, add = [], []
    for op, i, k, m, n in difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
        if op != "equal":
            add += b[m:n]
            word = turned(a[i:k], b[m:n])
            if word:
                out.append("takes out the word \"%s\"" % word)
            if any(code_a[i:k]) or any(code_b[m:n]):
                out.append("changes a block of code or commands")
    gone = sum((words(a) - words(b)).values())
    if gone > AUTO_GONE:
        out.append("takes out %d words, at most %d" % (gone, AUTO_GONE))

    spans = {s for x in a for s in SPAN.findall(x)}
    links = {t for _, t in LINK.findall(old)}
    dotted = {x.rstrip(".-") for x in DOTTED.findall(old)} | {"e.g", "i.e"}
    short = names | {posixpath.basename(n) for n in names}

    def target_ok(t):
        t, _, mark = t.partition("#")
        if not re.fullmatch(r"[\w./-]*", t, re.A) or not re.fullmatch(r"[\w-]*", mark, re.A) or "//" in t:
            return False
        return posixpath.normpath(posixpath.join(posixpath.dirname(path), t)) in names

    for line in add:
        if len(line) > 3000:
            out.append("a line of %d characters" % len(line))
            continue
        strange = [ch for ch in line if not " " <= ch <= "~" and ch not in old]
        if strange:
            out.append("a character that this page did not have (U+%04X)" % ord(strange[0]))
        for s in SPAN.findall(line):
            if s not in spans and s.rstrip("/") not in short:
                out.append("a command or name that this page did not have: %s" % show(s))
        rest = SPAN.sub(" ", line)
        for _, t in LINK.findall(rest):
            if t not in links and not target_ok(t):
                out.append("a link that does not lead to a file of this repository: %s" % show(t))
        rest = LINK.sub(r"\1", rest)
        x = re.search(r"[<\\@`]|~(?!\d)|&[#\w]|\][(\[:]|//|\w/[\w.-]+#\d|(?i:\bwww\.|\bmailto:)", rest)
        if x:
            out.append("a link, an address or an active part of a page: %s" % show(rest[max(0, x.start() - 10):][:60]))
        for t in DOTTED.findall(rest):
            if t.rstrip(".-") not in dotted | short:
                out.append("a name with a dot that this page did not have: %s" % show(t))
        for rx, what in WORDS:
            m = re.search(rx, line)
            if m:
                out.append("%s: %s" % (what, show(m.group(0))))
    return list(dict.fromkeys(out))[:8]


START, MERGE = "start", "merge"


class Why(list):
    """Reasons that need the owner.  START: without the owner not even the checks may be started.
    MERGE: this tool does not merge it at all, whoever says yes."""

    def add(self, path, text, *stops):
        self.append((path, text, stops))

    def stops(self, what):
        return any(what in s for _, _, s in self)


def tool(path):
    """a tool of this checkout"""
    spec = importlib.util.spec_from_file_location("rules", os.path.join(HERE, path))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def speed_rules():
    return tool(SPEED)


def look_at_patch(api, repo, path, blob, now, why, notes):
    """The one new patch of a core.  Returns the core."""
    rules = speed_rules()
    core, number = rules.place(path)
    with open(os.path.join(HERE, SPEED), "rb") as f:
        if now.get(SPEED, (0, 0, ""))[2] != blob_id(f.read()):
            why.add(None, "this copy of %s is not the one on %s: update your checkout of %s" % (SPEED, MAIN, MAIN), MERGE)
    there = rules.patches(now, core)
    if number != max(there, default=0) + 1:
        why.add(path, "the next patch of %s on %s has the number %04d" % (core, MAIN, max(there, default=0) + 1))
    reasons, more = rules.text_reasons(contents(api, repo, blob), core)
    for r in reasons:
        why.add(path, show(r))
    notes += more
    return core


def look_at_files(api, repo, pr, sha, why, notes):
    """Everything about the content.  Adds the reasons to why.  Returns the core of a speed change, or None, and
    the names of all files."""
    speed = None
    count = need(pr, "changed_files", int)
    if not 0 < count <= MOST_FILES:
        why.add(None, "%d files, at most %d" % (count, MOST_FILES), START)
    files = []
    for page in range(1, 31):
        part = api.get("repos/%s/pulls/%d/files?per_page=100&page=%d" % (repo, pr["number"], page))
        if not isinstance(part, list):
            raise Unsure("a list of files that is none")
        files += part
        if len(part) < 100:
            break
    if len(files) != count:
        why.add(None, "GitHub names %d of %d changed files" % (len(files), count), START, MERGE)
    base = commit_id(need(api.get("repos/%s/compare/%s...%s" % (repo, MAIN, sha)), "merge_base_commit.sha", str))
    old, new, now = tree(api, repo, base), tree(api, repo, sha), tree(api, repo, MAIN)
    with open(os.path.join(HERE, ME), "rb") as f:
        me = f.read()
    if now.get(ME, (0, 0, ""))[2] != blob_id(me):
        why.add(None, "this copy of %s is not the one on %s: update your checkout of %s" % (ME, MAIN, MAIN), MERGE)
    known = {p.lower(): p for p in now}
    names = set(now)
    for p in now:
        while "/" in p:
            p = p.rsplit("/", 1)[0]
            names.add(p)
    lines, named = 0, set()
    for f in files:
        path = need(f, "filename", str)
        status = need(f, "status", str)
        both = [path]
        if status == "renamed":
            both.append(need(f, "previous_filename", str))
        named.update(both)
        if count == 1 and status == "added" and path not in old and new.get(path, ("",))[0] == "100644" and speed_rules().place(path):
            speed = look_at_patch(api, repo, path, new[path][2], now, why, notes)
        mine = [(p, None if speed else owner_path(p)) for p in both]
        for p, r in mine:
            if r:
                why.add(p, r, *([START] if p.lower().startswith(".github") else []))
        if status != "modified" and not speed:
            why.add(path, "is %s; only a correction in a page that is there can go without the owner" % show(status))
        if known.get(path.lower(), path) != path:
            why.add(path, "differs from %s only in upper and lower case" % known[path.lower()])
        lines += need(f, "additions", int) + need(f, "deletions", int)
        # what the two lists of files say, which know the modes
        if status != "removed":
            mode, what, blob = new.get(path, ("", "", ""))
            if what != "blob" or mode not in ("100644", "100755"):
                why.add(path, "is a symbolic link, a submodule or not there (%s)" % (mode or "none"), START, MERGE)
            if blob != need(f, "sha", str):
                why.add(path, "has other contents than GitHub shows", START, MERGE)
            before = old.get(both[-1])
            if (before[0] if before else "100644") != mode:
                why.add(path, "has a new mode (%s)" % mode)
            if (status == "added") != (before is None):
                why.add(path, "was there before, or was not", START, MERGE)
        if not (status == "renamed" and f.get("changes") == 0 and "patch" not in f):
            # not needed for the rules, but it is what a reader has seen
            try:
                split_patch(f)
            except Unsure as e:
                why.add(path, str(e), START)
        if status == "modified" and len(files) <= MOST_FILES and not mine[0][1] and path in old and path in new:
            for r in text_reasons(path, contents(api, repo, old[path][2]), contents(api, repo, new[path][2]), names):
                why.add(path, r)
    lines = max(lines, need(pr, "additions", int) + need(pr, "deletions", int))
    if lines > MOST_LINES:
        why.add(None, "%d changed lines, at most %d" % (lines, MOST_LINES), START)
    elif lines > AUTO_LINES and not speed:
        why.add(None, "%d changed lines, at most %d for a correction" % (lines, AUTO_LINES))
    if set(p for p in old.keys() | new.keys() if old.get(p) != new.get(p)) != named:
        why.add(None, "the change has files that GitHub does not name", START, MERGE)
    return speed, named


def look_at_speed(api, repo, sha, core, later):
    """Did our workflow prove it, for this commit and for what main is now?  Nothing here is text of the pull request:
    its only file is the patch, so the workflow, the tests and the names of the jobs were those of main."""
    runs = need(api.get("repos/%s/actions/runs?head_sha=%s&event=pull_request&per_page=100" % (repo, sha)), "workflow_runs", list)
    runs = [r for r in runs if need(r, "path", str).split("@")[0] == WORKFLOW and need(r, "head_sha", str) == sha and
            need(r, "event", str) == "pull_request"]
    if not runs:
        return later.append("no run of %s for this commit" % WORKFLOW)
    last = max(runs, key=lambda r: need(r, "run_number", int))
    if last.get("status") != "completed" or last.get("conclusion") != "success":
        return later.append("the newest run of %s is not green" % WORKFLOW)
    got = api.get("repos/%s/actions/runs/%d/jobs?per_page=100" % (repo, need(last, "id", int)))
    if need(got, "total_count", int) != len(need(got, "jobs", list)):
        raise Unsure("a list of jobs that is cut off")
    ends = collections.defaultdict(list)
    for x in got["jobs"]:
        if need(x, "head_sha", str) != sha:
            raise Unsure("jobs of another commit")
        ends[need(x, "name", str)].append(x.get("conclusion") if x.get("status") == "completed" else "not finished")
    ours = [n for n in ends if n.startswith("speed: ") and n != "speed: text"]
    m = re.fullmatch(r"speed: (\w+) on ([0-9a-f]{64})", ours[0]) if len(ours) == 1 else None
    if not m or m[1] != core:
        return later.append("the checks have not measured %s" % core)
    for name in JOBS + (ours[0],):
        if ends.get(name) != ["success"]:
            later.append("the job %s: %s" % (name, show(", ".join(map(str, ends.get(name, ["is missing"]))))))
    # what was measured is this commit on top of a commit of main ...
    parents = [commit_id(need(x, "sha", str)) for x in need(api.get("repos/%s/git/commits/%s" % (repo, m[2])), "parents", list)]
    if len(parents) != 2 or parents[1] != sha:
        raise Unsure("a check of something else than this commit")
    # ... and main has nothing new since then that could matter
    since = api.get("repos/%s/compare/%s...%s" % (repo, parents[0], MAIN))
    if need(since, "status", str) not in ("identical", "ahead") or len(need(since, "files", list)) >= 300:
        raise Unsure("a check on top of something else than %s" % MAIN)
    for f in since["files"]:
        path = need(f, "filename", str)
        other = speed_rules().place(path)
        if owner_path(path) and not (other and other[0] != core and f.get("status") == "added"):
            return later.append("%s has changed since the checks (%s): close it and open it again, then they run anew" % (
                MAIN, show(path)))


def look_at_checks(api, repo, sha, named, why, later):
    """The automatic checks of exactly this commit.  Returns the runs that wait for a yes.  All of them must be green,
    but for "speed: ...": without that proof the owner decides, for a change that repairs something changes pictures.
    A job of CARD may be left out only if all files of the change (named) are of the kind that no card needs."""
    runs = api.get("repos/%s/actions/runs?head_sha=%s&per_page=100" % (repo, sha))
    if need(runs, "total_count", int) != len(need(runs, "workflow_runs", list)):
        raise Unsure("a list of runs that is cut off")
    suites, wait = set(), []
    for r in runs["workflow_runs"]:
        if need(r, "head_sha", str) != sha:
            raise Unsure("runs of another commit")
        ours = need(r, "path", str).split("@")[0] == WORKFLOW and need(r, "event", str) == "pull_request"
        if r.get("conclusion") == "action_required" or r.get("status") in ("action_required", "waiting"):
            wait.append(need(r, "id", int))
        elif ours and r.get("status") == "completed" and r.get("conclusion") in ("success", "failure"):
            suites.add(need(r, "check_suite_id", int))
    got = api.get("repos/%s/commits/%s/check-runs?per_page=100" % (repo, sha))
    if need(got, "total_count", int) != len(need(got, "check_runs", list)):
        raise Unsure("a list of checks that is cut off")
    good, need_card = 0, sorted(p for p in named if not tool(TEXT).free(p))
    for c in got["check_runs"]:
        name, end = need(c, "name", str), c.get("conclusion")
        if need(c, "head_sha", str) != sha:
            raise Unsure("checks of another commit")
        if c.get("status") != "completed":
            later.append("the check %s is not finished" % show(name))
        elif name == CHECK:
            if end != "success":
                later.append("the check %s ended with %s" % (CHECK, show(end)))
            elif need(c, "app.slug", str) != "github-actions" or need(c, "check_suite.id", int) not in suites:
                later.append("a check with the name %s that is not ours" % CHECK)
            else:
                good += 1
        elif name in CARD and end != "success" and need_card:
            later.append("the check %s ended with %s, but %s needs it" % (name, show(end), show(need_card[0])))
        elif name.startswith("speed: ") and end == "failure":
            why.add(None, "the check %s could not prove that it only gets faster" % show(name))
        elif end not in ("success", "skipped", "neutral"):
            later.append("the check %s ended with %s" % (show(name), show(end)))
    if wait:
        later.append("the checks wait for a yes (run %s)" % ", ".join(map(str, wait)))
    elif not got["check_runs"]:
        later.append("no checks for this commit")
    elif not good and not later:
        later.append("no finished check with the name %s from %s" % (CHECK, WORKFLOW))
    return wait


def judge(api, repo, number):
    """The class of a pull request, and why."""
    j = {"number": number, "sha": None, "class": "owner", "change": [], "later": [], "from": "?", "login": "?",
         "size": "?", "wait": [], "start": False, "notes": []}
    why = Why()
    try:
        pr = api.get("repos/%s/pulls/%d" % (repo, number))
        if need(pr, "number", int) != number:
            raise Unsure("another pull request")
        sha = j["sha"] = commit_id(need(pr, "head.sha", str))
        j["from"] = need(pr, "author_association", str)
        j["login"] = need(pr, "user.login", str)
        j["size"] = "%d files, +%d -%d" % (need(pr, "changed_files", int), need(pr, "additions", int), need(pr, "deletions", int))
        if j["from"] not in ("OWNER", "MEMBER", "COLLABORATOR", "CONTRIBUTOR", "FIRST_TIME_CONTRIBUTOR", "FIRST_TIMER", "NONE"):
            why.add(None, "an author GitHub knows as %s" % show(j["from"]))
        if need(pr, "state", str) != "open":
            why.add(None, "it is not open", MERGE)
        if need(pr, "base.ref", str) != MAIN or need(pr, "base.repo.full_name", str).lower() != repo.lower():
            why.add(None, "it is not for %s" % MAIN, START, MERGE)
        if not isinstance(need(pr, "head", dict).get("repo"), dict):
            why.add(None, "the repository it comes from is gone")
        if HOLD in [need(x, "name", str) for x in need(pr, "labels", list)]:
            why.add(None, "it has the label \"%s\"" % HOLD)
        if need(pr, "draft", bool):
            j["later"].append("it is a draft")
        if pr.get("mergeable") is not True:
            j["later"].append("it does not fit on %s" % MAIN if pr.get("mergeable") is False
                              else "GitHub has not yet tried whether it fits on %s" % MAIN)
        speed, named = look_at_files(api, repo, pr, sha, why, j["notes"])
        j["wait"] = look_at_checks(api, repo, sha, named, why, j["later"])
        if speed and not why and not j["later"]:
            look_at_speed(api, repo, sha, speed, j["later"])
        again = api.get("repos/%s/pulls/%d" % (repo, number))
        for key in ("head.sha", "base.ref", "state", "changed_files"):
            if need(again, key, (str, int)) != need(pr, key, (str, int)):
                raise Unsure("it changed while we looked")
    except Unsure as e:
        why.add(None, "not sure: %s" % e, START, MERGE)
    except Exception as e:   # a program error must not make anything "auto"
        why.add(None, "not sure: %s in %s" % (type(e).__name__, ME), START, MERGE)
    j["change"] = why
    j["start"] = not why.stops(START)
    if not why and not j["later"]:
        j["class"] = "speed" if speed else "auto"
    return j


def report(j):
    print("#%d at %s: %s" % (j["number"], j["sha"], j["class"]))
    print("  by %s (%s), %s" % (show(j["login"]), show(j["from"]), show(j["size"])))
    for path, r, _ in j["change"]:
        print("  owner: %s%s" % (show(path) + ": " if path else "", r))
    for r in j["later"]:
        print("  not now: %s" % r)
    for r in j["notes"][:40]:
        print("  read this line twice: %s" % show(r))
    if j["later"] and not j["change"]:
        print("  nothing in the change itself needs the owner; look again when this is settled")
    if j["wait"]:
        print("  the checks may be started: %s" % ("yes, run %s, after reading the whole change" % ", ".join(map(str, j["wait"]))
                                                  if j["start"] else "no, the owner decides"))


def main_state(api, repo):
    """None if the newest commit of main has green checks, else what is the matter."""
    top = commit_id(need(api.get("repos/%s/commits/%s" % (repo, MAIN)), "sha", str))
    runs = api.get("repos/%s/actions/runs?head_sha=%s&event=push&per_page=100" % (repo, top))
    ours = [r for r in need(runs, "workflow_runs", list) if need(r, "path", str).split("@")[0] == WORKFLOW and
            need(r, "head_sha", str) == top]
    if not ours:
        return "the newest commit of %s has no checks yet" % MAIN
    last = max(ours, key=lambda r: need(r, "run_number", int))
    if last.get("status") != "completed":
        return "the checks of the newest commit of %s are not finished: look again in the next run" % MAIN
    if last.get("conclusion") != "success":
        return "the checks of the newest commit of %s are not green: repair that first" % MAIN
    return None


def merge(api, repo, number, sha, title, now=None, yes=False):
    """Merge, if it still is "auto" or "speed" at this commit, or with yes=True after a yes for this commit.
    The commit goes along with the call: if somebody pushes in between, GitHub refuses.
    Returns (done, sentence)."""
    try:
        commit_id(sha)
        title = " ".join(title.split())
        if not re.fullmatch(r"[ -~]{8,72}", title) or re.search(r"[@#]|\[skip|\[ci|://", title):
            return False, "the title must be 8 to 72 plain characters in your own words, without @, # and addresses"
        if not yes:
            now = now or datetime.datetime.now(datetime.timezone.utc)
            since = (now - datetime.timedelta(hours=HOURS)).strftime("%Y-%m-%dT%H:%M:%SZ")
            last = api.get("repos/%s/commits?sha=%s&since=%s&per_page=100" % (repo, MAIN, since))
            if not isinstance(last, list) or len(last) >= 100:
                raise Unsure("a list of commits that is cut off")
            done = sum(MARK in need(c, "commit.message", str) for c in last)
            if done >= MOST_MERGES:
                return False, "%d merges in the last %d hours, no more today" % (done, HOURS)
        state = main_state(api, repo)
        if state and not yes:
            return False, state
        j = judge(api, repo, number)
        if yes or j["class"] == "owner" or j["sha"] != sha:
            report(j)
        if j["sha"] != sha:
            return False, "not merged: it has another commit now"
        if yes:
            if state:       # the change may be the repair
                print("  note: %s" % state)
            if j["change"].stops(MERGE) or j["later"]:
                return False, "not merged: the owner's yes does not replace green checks or a complete answer of GitHub"
        elif j["class"] == "owner":
            return False, "not merged: it is neither \"auto\" nor \"speed\""
        r = api.put("repos/%s/pulls/%d/merge" % (repo, number), {
            "sha": sha, "merge_method": "squash", "commit_title": "%s (#%d)" % (title, number),
            "commit_message": "Pull request #%d at %s.\n\n%s" % (number, sha, YES if yes else MARK)})
        if need(r, "merged", bool) is not True:
            raise Unsure("GitHub did not merge it")
        return True, "merged #%d as %s" % (number, commit_id(need(r, "sha", str)))
    except Unsure as e:
        return False, "not merged: %s" % e


def list_open(api, repo):
    """One line for each open pull request: is there something new for us?"""
    prs = api.get("repos/%s/pulls?state=open&sort=created&direction=asc&per_page=100" % repo)
    if not isinstance(prs, list):
        raise Unsure("no list")
    us = repo.split("/")[0].lower()
    for p in prs:
        n, sha = need(p, "number", int), commit_id(need(p, "head.sha", str))
        talk = []
        for what in ("issues/%d/comments", "pulls/%d/comments", "pulls/%d/reviews"):
            page = 1
            while True:
                c = api.get("repos/%s/%s?per_page=100&page=%d" % (repo, what % n, page))
                talk += c
                page += 1
                if len(c) < 100:
                    break
                if page > 30:
                    raise Unsure("#%d has too many comments" % n)
        ours = [c for c in talk if (c.get("user") or {}).get("login", "").lower() == us and LOOKED in (c.get("body") or "")]
        last = max((c.get("created_at") or c.get("submitted_at") or "" for c in ours), default="")
        # a review with nothing but remarks on lines comes as those remarks; one that is not sent yet has no time
        fresh = sum(1 for c in talk if (c.get("updated_at") or c.get("submitted_at") or "") > last and
                    (c.get("body") or c.get("state") == "CHANGES_REQUESTED") and
                    (c.get("user") or {}).get("login", "").lower() != us)
        if not any(LOOKED + sha in c["body"] for c in ours):
            state = "new commit" if ours else "new"
        else:
            state = "%d new comments or reviews" % fresh if fresh else "answered"
        print("#%d %s %s%s" % (n, sha, state, ", draft" if p.get("draft") else ""))
    if len(prs) >= 100:
        print("there may be more: only the oldest 100 are here")
    if not prs:
        print("no open pull requests")


def main(argv):
    api, repo, args = Gh(), REPO, list(argv)
    if "--repo" in args[:-1]:
        i = args.index("--repo")
        repo = args[i + 1]
        del args[i:i + 2]
    if args == ["--list"] and re.fullmatch(r"[\w.-]+/[\w.-]+", repo):
        try:
            list_open(api, repo)
            return 0
        except (Unsure, KeyError, TypeError) as e:
            print("pr-class.py: could not read the list: %s" % show(str(e)))
            return 1
    if not args or not re.fullmatch(r"[1-9][0-9]{0,6}", args[0]) or not re.fullmatch(r"[\w.-]+/[\w.-]+", repo):
        print(__doc__, file=sys.stderr)
        return 2
    if len(args) == 1:
        j = judge(api, repo, int(args[0]))
        report(j)
        return 0 if j["class"] != "owner" else 1
    if len(args) == 5 and args[1] in ("--merge", "--owner-said-yes") and args[3] == "--title":
        ok, text = merge(api, repo, int(args[0]), args[2], args[4], yes=args[1] == "--owner-said-yes")
        print("pr-class.py: %s" % text)
        return 0 if ok else 1
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
