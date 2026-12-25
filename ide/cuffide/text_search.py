"""Searching the files of a folder. Nothing here needs a window."""

import fnmatch
import os
import re
from pathlib import Path

from .files import is_link


SEARCH_LIMIT = 5000
SEARCH_SKIP_DIRS = {"node_modules", "__pycache__"}
SEARCH_MAX_FILE = 2_000_000
SEARCH_MAX_LINE = 20000


def compile_search(query, case=False, word=False, regex=False):
    pattern = query if regex else re.escape(query)
    if word:
        pattern = r"(?<![A-Za-z0-9_])(?:" + pattern + r")(?![A-Za-z0-9_])"
    return re.compile(pattern, 0 if case else re.IGNORECASE)


def file_filter(text):
    """'*.cuff, src' includes; '!build' excludes. Returns (accept(rel), prune_dir(rel))."""
    includes, excludes = [], []
    for part in text.split(","):
        part = part.strip().replace("\\", "/")
        if not part:
            continue
        exclude = part.startswith("!")
        part = part.lstrip("!").strip().rstrip("/")
        if part:
            (excludes if exclude else includes).append(part)

    def hit(rel, patterns):
        name = rel.rsplit("/", 1)[-1]
        return any(
            fnmatch.fnmatch(name, pattern)
            or fnmatch.fnmatch(rel, pattern)
            or rel == pattern
            or rel.startswith(pattern + "/")
            for pattern in patterns
        )

    def accept(rel):
        if excludes and hit(rel, excludes):
            return False
        return not includes or hit(rel, includes)

    def prune(rel):
        return bool(excludes) and hit(rel, excludes)

    return accept, prune


def preview_line(line, start):
    lead = len(line) - len(line.lstrip())
    begin = lead if start - lead <= 30 else start - 30
    text = ("…" if begin > lead else "") + line[begin : begin + 160]
    return text.replace("\t", " ").rstrip()


def scan_text(regex, text, limit):
    hits = []
    for number, line in enumerate(text.replace("\r\n", "\n").split("\n"), 1):
        if len(line) > SEARCH_MAX_LINE:
            continue
        for match in regex.finditer(line):
            if match.end() == match.start():
                continue
            hits.append(
                (
                    number,
                    match.start(),
                    match.end() - match.start(),
                    preview_line(line, match.start()),
                )
            )
            if len(hits) >= limit:
                return hits
    return hits


def relative_to(root, path):
    if root is None:
        return Path(path).name
    base = os.path.normcase(str(root)).rstrip("/\\")
    full = os.path.normcase(str(path))
    if full.startswith(base + os.sep) or full.startswith(base + "/"):
        return str(path)[len(base) + 1 :].replace("\\", "/")
    return None


def search_files(root, regex, patterns, open_texts, untitled, cancel, limit, state
):
    """Yield (path, doc, relative_name, hits) per file. Open documents are searched from
    their unsaved text; everything else is read from disk."""
    accept, prune = file_filter(patterns)
    remaining = limit

    def take(path, doc, rel, text):
        # Ask for one hit more than the room left: that is how a full list is told
        # from a cut-off one.
        nonlocal remaining
        hits = scan_text(regex, text, remaining + 1)
        if not hits:
            return None
        if len(hits) > remaining:
            hits = hits[:remaining]
            state["truncated"] = True
        remaining -= len(hits)
        return (path, doc, rel, hits) if hits else None

    for key in sorted(open_texts):
        if cancel.is_set():
            return
        path, text = open_texts[key]
        rel = relative_to(root, path)
        if rel is None or not accept(rel):
            continue
        found = take(path, None, rel, text)
        if found:
            yield found
        if state["truncated"]:
            return
    for doc, name, text in untitled:
        if cancel.is_set():
            return
        if not accept(name):
            continue
        found = take(None, doc, name, text)
        if found:
            yield found
        if state["truncated"]:
            return
    if root is None:
        return
    for dirpath, dirnames, filenames in os.walk(root):
        if cancel.is_set():
            return
        kept = []
        for name in sorted(dirnames, key=str.lower):
            if name.startswith(".") or name in SEARCH_SKIP_DIRS:
                continue
            full = os.path.join(dirpath, name)
            if is_link(full):
                continue
            rel = relative_to(root, full)
            if rel is not None and prune(rel):
                continue
            kept.append(name)
        dirnames[:] = kept
        for name in sorted(filenames, key=str.lower):
            if cancel.is_set():
                return
            path = Path(dirpath) / name
            if os.path.normcase(str(path)) in open_texts:
                continue
            rel = relative_to(root, path)
            if rel is None or not accept(rel):
                continue
            try:
                if os.path.getsize(path) > SEARCH_MAX_FILE:
                    continue
                with open(path, "rb") as handle:
                    raw = handle.read(SEARCH_MAX_FILE + 1)
            except OSError:
                continue
            if b"\0" in raw[:8192]:
                continue
            try:
                text = raw.decode("utf-8-sig")
            except UnicodeDecodeError:
                continue
            found = take(path, None, rel, text)
            if found:
                yield found
            if state["truncated"]:
                return
