#!/usr/bin/env python3
"""Post a line-level summary of a git commit to a Discord webhook.

    python tools/discord_notify.py                 # the commit just made
    python tools/discord_notify.py --commit abc123
    python tools/discord_notify.py --dry-run       # print, do not send

Every changed line is reported with its line number in the new file ("+ L42:")
or in the old file when it was removed ("- L42:"), so the message says exactly
which line changed and what it became.

The webhook URL is read from $DISCORD_WEBHOOK_URL, or from the file
.git/discord_webhook (that file lives inside .git, so it is never committed and
never pushed). Without a URL the script does nothing and exits 0, which keeps
the post-commit hook from ever breaking a commit.
"""
import json
import os
import re
import subprocess
import sys
import urllib.error
import urllib.request

HUNK = re.compile(r"^@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@")
LINES_PER_MESSAGE = 12
TEXT_LIMIT = 150
# One commit must stay readable in a chat channel: report at most this many
# changed lines, and this many per file, then say how much was left out.
MAX_LINES = 60
PER_FILE = 16


def git(*args):
    done = subprocess.run(
        ["git", *args], capture_output=True, text=True, encoding="utf-8", errors="replace"
    )
    return done.stdout.rstrip("\n") if done.returncode == 0 else ""


def diff_for(rev):
    done = subprocess.run(
        ["git", "diff", "--unified=0", "--no-color", "--no-ext-diff", rev + "^", rev],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if done.returncode == 0:
        return done.stdout
    # First commit: no parent, so diff against the empty tree.
    return git("show", "--root", "--format=", "--unified=0", "--no-color", rev)


def parse(text):
    """-> [{"path": str, "deleted": bool, "lines": [(sign, number, text), ...]}]"""
    files = []
    cur = None
    old_no = new_no = 0
    for line in text.splitlines():
        if line.startswith("diff --git "):
            cur = {"path": None, "deleted": False, "lines": []}
            files.append(cur)
            continue
        if cur is None:
            continue
        if line.startswith("--- "):
            # "--- /dev/null" means the file did not exist before: it was added.
            continue
        if line.startswith("+++ "):
            path = line[4:].strip()
            if path == "/dev/null":
                cur["deleted"] = True
                continue
            cur["path"] = path[2:] if path.startswith("b/") else path
            continue
        match = HUNK.match(line)
        if match:
            old_no, new_no = int(match.group(1)), int(match.group(2))
            continue
        if line.startswith("+"):
            cur["lines"].append(("+", new_no, line[1:]))
            new_no += 1
        elif line.startswith("-"):
            cur["lines"].append(("-", old_no, line[1:]))
            old_no += 1
    return [f for f in files if f["path"] and f["lines"]]


def pieces(files):
    """Sections of at most LINES_PER_MESSAGE lines, each ready for a code block."""
    out = []
    budget = MAX_LINES
    skipped = 0
    skipped_files = 0
    for entry in files:
        name = entry["path"] + (" (deleted)" if entry["deleted"] else "")
        lines = entry["lines"]
        take = min(len(lines), PER_FILE, max(budget, 0))
        if take == 0:
            skipped += len(lines)
            skipped_files += 1
            continue
        shown = lines[:take]
        for start in range(0, len(shown), LINES_PER_MESSAGE):
            chunk = shown[start : start + LINES_PER_MESSAGE]
            body = [name if start == 0 else name + " (cont.)"]
            for sign, number, text in chunk:
                text = text.rstrip()
                if len(text) > TEXT_LIMIT:
                    text = text[: TEXT_LIMIT - 1] + "\u2026"
                body.append("%s L%d: %s" % (sign, number, text))
            out.append("\n".join(body))
        budget -= take
        if len(lines) > take:
            out.append("%s: ... %d more line(s) not shown" % (name, len(lines) - take))
            skipped += len(lines) - take
    if skipped_files:
        out.append(
            "... %d more changed line(s) in %d file(s); `git show` has the rest"
            % (skipped, skipped_files)
        )
    return out


def header(rev):
    subject = git("show", "-s", "--format=%s", rev)
    short = git("show", "-s", "--format=%h", rev)
    branch = git("rev-parse", "--abbrev-ref", "HEAD")
    stat = git("diff", "--shortstat", rev + "^", rev) or git(
        "show", "--root", "--shortstat", "--format=", rev
    )
    stat = " ".join(stat.split())
    when = git("show", "-s", "--format=%cd", "--date=format:%Y-%m-%d %H:%M", rev)
    first = "**%s %s**" % (short, subject)
    second = "`%s` \u00b7 %s \u00b7 %s" % (branch, stat or "no stat", when)
    return first + "\n" + second


def messages(rev):
    body = pieces(parse(diff_for(rev)))
    if not body:
        return []
    head = header(rev)
    out = []
    current = head + "\n```diff\n"
    for section in body:
        block = section + "\n"
        if len(current) + len(block) + 4 > 1900:
            out.append(current + "```")
            current = "```diff\n"
        current += block
    out.append(current + "```")
    return out


def webhook_url():
    url = os.environ.get("DISCORD_WEBHOOK_URL") or os.environ.get("MOS_DISCORD_WEBHOOK")
    if url:
        return url.strip()
    git_dir = git("rev-parse", "--git-dir")
    if not git_dir:
        return None
    path = os.path.join(git_dir, "discord_webhook")
    if not os.path.isfile(path):
        return None
    with open(path, "r", encoding="utf-8") as handle:
        return handle.read().strip() or None


def send(url, content):
    payload = json.dumps({"content": content, "allowed_mentions": {"parse": []}}).encode("utf-8")
    request = urllib.request.Request(
        url,
        data=payload,
        headers={"Content-Type": "application/json", "User-Agent": "MasstelOS-notify"},
    )
    with urllib.request.urlopen(request, timeout=20) as response:
        return response.status


def main(argv):
    rev = "HEAD"
    dry = False
    index = 1
    while index < len(argv):
        if argv[index] == "--commit" and index + 1 < len(argv):
            rev = argv[index + 1]
            index += 2
            continue
        if argv[index] == "--dry-run":
            dry = True
        index += 1

    rev = git("rev-parse", rev) or rev
    parts = messages(rev)
    if not parts:
        print("discord_notify: no changed lines to report")
        return 0
    if dry:
        for part in parts:
            print(part)
            print("-" * 60)
        return 0

    url = webhook_url()
    if not url:
        print("discord_notify: no webhook configured (set DISCORD_WEBHOOK_URL or .git/discord_webhook)")
        return 0
    for part in parts:
        try:
            status = send(url, part)
            print("discord_notify: sent %d chars (HTTP %s)" % (len(part), status))
        except (urllib.error.URLError, urllib.error.HTTPError, OSError) as err:
            print("discord_notify: send failed: %s" % err)
            return 0
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
