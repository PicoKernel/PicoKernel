#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2025 PicoKernel Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Keep Forgejo issues and source @todo annotations in sync, in both directions.

Subcommands:
  labels  Write the repository's label names to a JSON file. parse_todos.py
          validates @todo tags against this list, so labels are managed on
          Codeberg only.
  sync    Compare parse_todos.py output with the issues labelled "Todo":
            - a new @todo opens an issue
            - a removed @todo closes its issue (with a comment)
            - a @todo that reappears reopens an issue the bot closed
            - a moved @todo updates the source location in the issue body
          Issues closed by hand are never reopened.

Environment: FORGEJO_URL, REPO (owner/name), TOKEN. Optional: SHA, DRY_RUN,
FORCE_CLOSE, MAX_NEW.
"""
import argparse
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

TODO_LABEL = "Todo"
TODO_LABEL_COLOR = "#ededed"
FP_RE = re.compile(r"<!--\s*todo-fingerprint:\s*([0-9a-f]+)\s*-->")
LOC_RE = re.compile(r"\*\*Source Location:\*\* `[^`\n]*`")
AUTO_CLOSED = "<!-- todo-sync: auto-closed -->"
PAGE = 50
GUARD_MIN = 6  # never refuse to close fewer issues than this


def truthy(value) -> bool:
    return str(value or "").strip().lower() in ("1", "true", "yes")


class Forgejo:
    def __init__(self, base, repo, token, dry_run=False):
        self.base = base.rstrip("/") + "/api/v1"
        self.repo = repo
        self.token = token
        self.dry_run = dry_run

    def request(self, method, path, body=None, mutating=False):
        if mutating and self.dry_run:
            print(f"  [dry-run] {method} {path}")
            return None
        url = f"{self.base}{path}"
        data = json.dumps(body).encode() if body is not None else None
        headers = {
            "Content-Type": "application/json",
            "Authorization": f"token {self.token}",
        }
        for attempt in range(4):
            req = urllib.request.Request(url, data=data, headers=headers, method=method)
            try:
                with urllib.request.urlopen(req, timeout=30) as resp:
                    raw = resp.read()
                    return json.loads(raw) if raw else None
            except urllib.error.HTTPError as err:
                if err.code in (429, 502, 503, 504):
                    if attempt < 3:
                        time.sleep(2 ** attempt)
                        continue
                    print(f"::warning::Forgejo unavailable ({err.code}); stopping sync.")
                    sys.exit(0)
                print(f"API error: {method} {url} -> {err.code}")
                print(err.read().decode(errors="replace"))
                raise
            except urllib.error.URLError as err:
                if attempt < 3:
                    time.sleep(2 ** attempt)
                    continue
                print(f"::warning::Cannot reach Forgejo ({err.reason}); stopping sync.")
                sys.exit(0)

    def paged(self, path, params=None):
        page = 1
        while True:
            query = dict(params or {}, limit=PAGE, page=page)
            items = self.request("GET", f"{path}?{urllib.parse.urlencode(query)}")
            if not items:
                return
            yield from items
            if len(items) < PAGE:
                return
            page += 1

    def labels(self):
        return {l["name"]: l["id"] for l in self.paged(f"/repos/{self.repo}/labels")}


def client(dry_run=False):
    for key in ("FORGEJO_URL", "REPO", "TOKEN"):
        if not os.environ.get(key):
            sys.exit(f"error: environment variable {key} is not set")
    return Forgejo(os.environ["FORGEJO_URL"], os.environ["REPO"],
                   os.environ["TOKEN"], dry_run)


def cmd_labels(args):
    names = sorted(client().labels())
    with open(args.out, "w", encoding="utf-8") as fh:
        json.dump(names, fh)
    print(f"Fetched {len(names)} label(s): {', '.join(names)}")


def issue_body(todo, fp):
    return (
        f"<!-- todo-fingerprint: {fp} -->\n\n"
        f"**Source Location:** `{todo['file']}:{todo['line']}`\n\n"
        f"**Task:**\n{todo['description']}\n\n"
        f"---\n"
        f"**Checklist**\n"
        f"- [ ] Implementation complete\n"
        f"- [ ] Tests written and passing\n"
        f"- [ ] Doxygen `@todo` removed from source\n"
        f"- [ ] PR linked to this issue\n"
    )


def cmd_sync(args):
    fj = client(args.dry_run)
    repo = fj.repo
    todos = json.load(open(args.todos, encoding="utf-8"))
    current = {t["fingerprint"]: t for t in todos}
    sha = (os.environ.get("SHA") or "")[:8]
    where = f" (commit {sha})" if sha else ""

    labels = fj.labels()
    if TODO_LABEL not in labels:
        print(f"Creating missing label '{TODO_LABEL}'")
        made = fj.request("POST", f"/repos/{repo}/labels",
                          {"name": TODO_LABEL, "color": TODO_LABEL_COLOR},
                          mutating=True)
        labels[TODO_LABEL] = made["id"] if made else 0
    for t in todos:
        for tag in t["tags"]:
            if tag not in labels:
                sys.exit(f"error: {t['file']}:{t['line']}: no repository label '{tag}'")

    # Every issue the bot manages (open or closed), keyed by fingerprint.
    tracked = {}
    for iss in fj.paged(f"/repos/{repo}/issues",
                        {"type": "issues", "state": "all", "labels": TODO_LABEL}):
        m = FP_RE.search(iss.get("body") or "")
        if not m:
            continue
        old = tracked.get(m.group(1))
        if old is None or (old["state"] != "open" and iss["state"] == "open"):
            tracked[m.group(1)] = iss

    created = reopened = relocated = closed = 0

    # 1. Source -> issues: open, reopen, relocate.
    for fp, t in current.items():
        iss = tracked.get(fp)
        if iss is None:
            if created >= args.max_new:
                continue
            ids = [labels[TODO_LABEL]] + [labels[x] for x in dict.fromkeys(t["tags"])]
            fj.request("POST", f"/repos/{repo}/issues", {
                "title": f"[TODO] {t['description'][:72]}",
                "body": issue_body(t, fp),
                "labels": ids,
            }, mutating=True)
            print(f"  open   [{fp}] {t['description'][:60]}")
            created += 1
            continue

        body = iss.get("body") or ""
        if iss["state"] != "open":
            if AUTO_CLOSED in body:
                body = body.replace("\n\n" + AUTO_CLOSED, "").replace(AUTO_CLOSED, "")
                fj.request("PATCH", f"/repos/{repo}/issues/{iss['number']}",
                           {"state": "open", "body": body}, mutating=True)
                fj.request("POST", f"/repos/{repo}/issues/{iss['number']}/comments",
                           {"body": f"The `@todo` is present in the source again{where}; reopening."},
                           mutating=True)
                print(f"  reopen [{fp}] #{iss['number']}")
                reopened += 1
            else:
                print(f"::warning::#{iss['number']} was closed manually but the @todo "
                      f"still exists at {t['file']}:{t['line']}")
            continue

        new_loc = f"**Source Location:** `{t['file']}:{t['line']}`"
        m = LOC_RE.search(body)
        if m and m.group(0) != new_loc:
            body = LOC_RE.sub(lambda _m: new_loc, body, count=1)
            fj.request("PATCH", f"/repos/{repo}/issues/{iss['number']}",
                       {"body": body}, mutating=True)
            print(f"  moved  [{fp}] #{iss['number']} -> {t['file']}:{t['line']}")
            relocated += 1

    # 2. Issues -> source: close issues whose @todo is gone.
    open_tracked = {fp: i for fp, i in tracked.items() if i["state"] == "open"}
    stale = {fp: i for fp, i in open_tracked.items() if fp not in current}
    if (len(stale) >= GUARD_MIN and len(stale) * 2 > len(open_tracked)
            and not args.force_close):
        sys.exit(f"error: refusing to close {len(stale)} of {len(open_tracked)} open "
                 f"todo issues in one run (parser or path problem?). "
                 f"Re-run manually with force_close to confirm.")
    for fp, iss in stale.items():
        body = (iss.get("body") or "").rstrip("\n") + "\n\n" + AUTO_CLOSED
        fj.request("POST", f"/repos/{repo}/issues/{iss['number']}/comments",
                   {"body": f"The `@todo` for this task is no longer in the source on "
                            f"`main`{where}, so this issue was closed automatically. "
                            f"It will be reopened if the annotation returns."},
                   mutating=True)
        fj.request("PATCH", f"/repos/{repo}/issues/{iss['number']}",
                   {"state": "closed", "body": body}, mutating=True)
        print(f"  close  [{fp}] #{iss['number']}")
        closed += 1

    pending = sum(1 for fp in current if fp not in tracked) - created
    print(f"\nDone: {created} opened, {closed} closed, {reopened} reopened, "
          f"{relocated} moved, {len(current) - created} already tracked"
          + (f", {pending} waiting for the next run (limit {args.max_new})" if pending else "")
          + (" [dry run]" if args.dry_run else "") + ".")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    lab = sub.add_parser("labels", help="write repository label names to a file")
    lab.add_argument("--out", required=True)
    syn = sub.add_parser("sync", help="sync @todo annotations with issues")
    syn.add_argument("--todos", required=True, help="JSON from parse_todos.py")
    syn.add_argument("--max-new", type=int,
                     default=int(os.environ.get("MAX_NEW") or 5))
    syn.add_argument("--dry-run", action="store_true",
                     default=truthy(os.environ.get("DRY_RUN")))
    syn.add_argument("--force-close", action="store_true",
                     default=truthy(os.environ.get("FORCE_CLOSE")))
    args = ap.parse_args()
    {"labels": cmd_labels, "sync": cmd_sync}[args.cmd](args)


if __name__ == "__main__":
    main()
