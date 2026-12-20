#!/usr/bin/env python3
"""Sets the version of a release.

    python3 sync-version.py 6.7.0     make 6.7.0 the version
    python3 sync-version.py           show the version, and fail if a copy of it differs

The version is set in VERSION.txt at the root of the repository, one line such as 6.7.0. It is not called VERSION: where
names ignore case, a file of that name in a folder on the include path stands in for the standard header <version>. The
Windows installer and the IDE read the file. Two files need a copy of their own, and this script writes them:

    engine/Version.h    kVersion, so that the engine stands alone (cuffc, cuffsh, cufffmt and the npm package's
                        cuffVersion() show it, and a host reads it as cuff::kVersion)
    npm/package.json    "version", because npm reads only that file

Only the number is replaced; the rest of each file, its line endings included, is left as it is. tools/docs.py check
fails when a copy differs from VERSION.txt. docs/CHANGELOG.md is not touched: the release workflow writes its entry when the
release is published.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
VERSION_FILE = ROOT / "VERSION.txt"
COPIES = [
    ("engine/Version.h", re.compile(r'(kVersion\s*=\s*")([^"]*)(")')),
    ("npm/package.json", re.compile(r'^(\s*"version"\s*:\s*")([^"]*)(")', re.M)),
]
NUMBER = re.compile(r"\d+\.\d+\.\d+")


def main(argv):
    if len(argv) > 1 or (argv and argv[0] in ("-h", "--help")):
        print(__doc__.strip())
        return 0 if argv and argv[0] in ("-h", "--help") else 2

    current = VERSION_FILE.read_text(encoding="utf-8").strip()
    if not NUMBER.fullmatch(current):
        print("VERSION.txt: expected one line, MAJOR.MINOR.PATCH; found %r" % current, file=sys.stderr)
        return 1
    texts, found = {}, {}
    for rel, pattern in COPIES:
        texts[rel] = (ROOT / rel).read_bytes().decode("utf-8")
        matches = pattern.findall(texts[rel])
        if len(matches) != 1:
            print("%s: expected one version, found %d" % (rel, len(matches)), file=sys.stderr)
            return 1
        found[rel] = matches[0][1]

    if not argv:
        print("%-18s %s" % ("VERSION.txt", current))
        for rel, version in found.items():
            print("%-18s %s" % (rel, version))
        if any(v != current for v in found.values()):
            print("a copy differs from VERSION.txt; run: python3 sync-version.py %s" % current, file=sys.stderr)
            return 1
        return 0

    version = argv[0][1:] if argv[0].startswith("v") else argv[0]
    if not NUMBER.fullmatch(version):
        print("a version is MAJOR.MINOR.PATCH, such as 6.7.0; got %r" % argv[0], file=sys.stderr)
        return 2

    VERSION_FILE.write_bytes((version + "\n").encode("utf-8"))
    print("%-18s %s -> %s" % ("VERSION.txt", current, version))
    for rel, pattern in COPIES:
        text = pattern.sub(lambda m: m.group(1) + version + m.group(3), texts[rel], count=1)
        (ROOT / rel).write_bytes(text.encode("utf-8"))
        print("%-18s %s -> %s" % (rel, found[rel], version))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
