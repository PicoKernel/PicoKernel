#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2025 PicoKernel Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract Doxygen @todo annotations from the source tree as JSON.

Tags are validated against the repository's labels when --labels FILE is given
(a JSON list of label names written by `sync_todos.py labels`). Without it, a
built-in default set is used, which keeps local runs working offline.
"""
import argparse
import re
import sys
import json
import hashlib
from pathlib import Path

DEFAULT_TAGS = {
    "Bug",
    "Cleanup",
    "Docs",
    "Driver",
    "Enhancement",
    "Interface",
    "Kernel",
    "Milestone",
    "Module",
    "Perf",
    "WIP",
}

TODO_RE = re.compile(
    r'@todo\s+'
    r'((?:\[[\w.-]+\]\s*)+)'
    r'(.+)$',
    re.MULTILINE
)
TAG_RE = re.compile(r'\[([\w.-]+)\]')

def fingerprint(file: str, tags: list, description: str) -> str:
    return hashlib.sha256(
        f"{file}:{','.join(tags)}:{description}".encode()
    ).hexdigest()[:8]

def load_valid_tags(labels_file) -> set:
    if not labels_file:
        return set(DEFAULT_TAGS)
    with open(labels_file, encoding="utf-8") as fh:
        return set(json.load(fh))

def parse_file(path: Path, valid_tags: set) -> list:
    results = []
    text = path.read_text(errors="replace")
    for lineno, line in enumerate(text.splitlines(), start=1):
        m = TODO_RE.search(line)
        if not m:
            continue
        tags = TAG_RE.findall(m.group(1))
        for tag in tags:
            if tag not in valid_tags:
                raise ValueError(
                    f"{path}:{lineno}: Invalid TODO tag '{tag}' "
                    f"(valid: {', '.join(sorted(valid_tags))})"
                )
        description = m.group(2).strip()
        results.append({
            "file": str(path),
            "line": lineno,
            "tags": tags,
            "description": description,
            "fingerprint": fingerprint(str(path), tags, description),
        })
    return results

def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("root", nargs="?", default=".", help="directory to scan")
    ap.add_argument("--labels", help="JSON list of valid tag names")
    args = ap.parse_args()

    valid_tags = load_valid_tags(args.labels)
    todos = []
    for ext in {".c", ".h", ".cpp", ".hpp"}:
        for f in Path(args.root).rglob(f"*{ext}"):
            todos.extend(parse_file(f, valid_tags))
    print(json.dumps(todos, indent=2))

if __name__ == "__main__":
    try:
        main()
    except ValueError as err:
        print(f"error: {err}", file=sys.stderr)
        sys.exit(1)
