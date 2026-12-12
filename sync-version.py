#!/usr/bin/env python3
"""Sets the version of a release in every file that holds it.

    python3 sync-version.py 6.7.0     write 6.7.0 into each file
    python3 sync-version.py           show the version each file holds

The files are cli/Version.h (kVersion: cuffsh --version, its banner, and the Windows installer, which reads it) and
npm/package.json ("version"). Only the number is replaced; the rest of each file, its line endings included, is left
as it is. docs/CHANGELOG.md is not touched: the release workflow writes its entry when the release is published.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent

FILES = [
    ("cli/Version.h", re.compile(r'(kVersion\s*=\s*")([^"]*)(")')),
    ("npm/package.json", re.compile(r'^(\s*"version"\s*:\s*")([^"]*)(")', re.M)),
]

VERSION = re.compile(r"\d+\.\d+\.\d+")


def read(rel):
    return (ROOT / rel).read_bytes().decode("utf-8")


def main(argv):
    if len(argv) > 1 or (argv and argv[0] in ("-h", "--help")):
        print(__doc__.strip())
        return 0 if argv and argv[0] in ("-h", "--help") else 2

    found = {}
    for rel, pattern in FILES:
        text = read(rel)
        matches = pattern.findall(text)
        if len(matches) != 1:
            print("%s: expected one version, found %d" % (rel, len(matches)), file=sys.stderr)
            return 1
        found[rel] = matches[0][1]

    if not argv:
        for rel, version in found.items():
            print("%-18s %s" % (rel, version))
        if len(set(found.values())) > 1:
            print("the files disagree", file=sys.stderr)
            return 1
        return 0

    version = argv[0][1:] if argv[0].startswith("v") else argv[0]
    if not VERSION.fullmatch(version):
        print("a version is MAJOR.MINOR.PATCH, such as 6.7.0; got %r" % argv[0], file=sys.stderr)
        return 2

    for rel, pattern in FILES:
        old = found[rel]
        if old == version:
            print("%-18s %s (unchanged)" % (rel, version))
            continue
        text = pattern.sub(lambda m: m.group(1) + version + m.group(3), read(rel), count=1)
        (ROOT / rel).write_bytes(text.encode("utf-8"))
        print("%-18s %s -> %s" % (rel, old, version))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
