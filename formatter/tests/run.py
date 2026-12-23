#!/usr/bin/env python3
"""Tests cufffmt, the source formatter.

    python3 formatter/tests/run.py formatter/cufffmt
    python3 formatter/tests/run.py formatter/cufffmt --variants 20 --seed 7

The sections:

    cases      each formatter/tests/cases/NAME.cuff must format to NAME.expected, and NAME.expected to itself
    corpus     every program under examples/ and tests/ that parses must already be formatted, so the house style
               of the repository and the formatter's rules never drift apart (formatter/tests/unformatted.txt lists
               the programs that are left unformatted on purpose); a file that does not parse must be refused with
               the engine's syntax error, never with a failed safety check
    variants   each corpus program is written again with other indentation (two spaces, tabs), extra spaces between
               tokens, spaces at the ends of lines and CRLF line ends; formatting a variant must give the program back
               (with CRLF kept)
    command    the options, the exit status, reading standard input, rewriting in place, and what is left untouched

Only the Python standard library is used. The exit status is 1 when anything fails.
"""
import argparse
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
CORPUS = [ROOT / "examples", ROOT / "tests"]
UNFORMATTED = HERE / "unformatted.txt"

FAILURES = []


def fail(section, message):
    FAILURES.append("%s: %s" % (section, message))


def run(binary, args, stdin=b"", cwd=None):
    done = subprocess.run([binary] + args, input=stdin, capture_output=True, cwd=cwd, timeout=60)
    return done.returncode, done.stdout, done.stderr.decode("utf-8", "replace")


def corpus_files():
    for top in CORPUS:
        for path in sorted(top.rglob("*.cuff")):
            yield path


def check_cases(binary):
    count = 0
    for source in sorted((HERE / "cases").glob("*.cuff")):
        expected_path = source.with_suffix(".expected")
        if not expected_path.exists():
            fail("cases", "%s has no %s" % (source.name, expected_path.name))
            continue
        expected = expected_path.read_bytes()
        status, out, err = run(binary, [str(source)])
        if status != 0 or out != expected:
            fail("cases", "%s: status %d, output differs from %s\n%s" % (source.name, status, expected_path.name, err))
        status, out, err = run(binary, ["--check", str(expected_path)])
        if status != 0:
            fail("cases", "%s is not stable: formatting it again changes it\n%s" % (expected_path.name, err))
        count += 1
    return count


def unformatted_on_purpose():
    """The paths in unformatted.txt, one per line from the repository root; # starts a comment."""
    paths = set()
    for line in UNFORMATTED.read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            paths.add(line)
    return paths


def check_corpus(binary):
    """Returns the programs that parse and are formatted, for the variants."""
    exempt = unformatted_on_purpose()
    for rel in sorted(exempt):
        if not (ROOT / rel).is_file():
            fail("corpus", "unformatted.txt names %s, which does not exist" % rel)
    programs = []
    for path in corpus_files():
        rel = path.relative_to(ROOT).as_posix()
        text = path.read_bytes()
        status, out, err = run(binary, [str(path)])
        if status == 0:
            if rel in exempt:
                if out == text:
                    fail("corpus", "%s is formatted; take it out of unformatted.txt" % rel)
                continue
            if out != text:
                fail("corpus", "%s is not formatted (run: cufffmt -i %s)" % (rel, rel))
            programs.append((rel, text))
        elif "it does not parse" not in err:
            fail("corpus", "%s was refused by a safety check, a bug in the formatter:\n%s" % (rel, err))
    return programs


def literal_spans(text):
    """The byte ranges of the strings, patterns and comments, as the engine's tokenizer finds them: whitespace inside
    them is part of the program, so a variant leaves it alone. Each is (start, end, kind)."""
    spans = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'" or (c in "fp" and text[i + 1:i + 2] == '"'):
            begin = i
            quote = '"' if c in "fp" else c
            i += 2 if c in "fp" else 1
            while i < n and text[i] != quote:
                i += 2 if text[i] == "\\" else 1
            i += 1
            if c == "p":
                while i < n and (text[i].isalnum() or text[i] == "_"):
                    i += 1
            spans.append((begin, i, "literal"))
        elif c.isalpha() or c == "_":
            begin = i
            while i < n and (text[i].isalnum() or text[i] == "_"):
                i += 1
            if text[begin:i] == "note" and text[i:i + 1] == ":":
                eol = text.find("\n", i)
                eol = n if eol < 0 else eol
                if text[i + 1:eol].strip(" \t\r") == "":
                    m = re.compile(r"endnote(?![A-Za-z0-9_])").search(text, eol)
                    i = n if m is None else m.end()
                    spans.append((begin, i, "block"))
                else:
                    i = eol
                    spans.append((begin, i, "comment"))
        elif c.isdigit():
            while i < n and (text[i].isalnum() or text[i] == "_"):
                i += 1
        else:
            i += 1
    return spans


def variant(text, rng):
    """The program with other whitespace between its tokens: other indentation (two spaces or tabs), more spaces where
    there is one, spaces at the ends of lines, CRLF line ends. Nothing inside a literal or a comment changes, nor a line
    that starts inside one, nor the indentation of a line that starts a block comment (its other lines move with it)."""
    spans = literal_spans(text)
    inside = bytearray(len(text) + 1)  # 1 inside a literal or a comment
    block_starts = set()
    for begin, end, kind in spans:
        for k in range(begin, end):
            inside[k] = 1
        if kind == "block":
            block_starts.add(begin)
    style = rng.choice(["two", "tabs", "same"])
    out = []
    at = 0
    for line in text.split("\n"):
        start, stop = at, at + len(line)
        at = stop + 1
        if start > 0 and inside[start - 1] and inside[start]:
            out.append(line)  # the line continues a literal or a block comment
            continue
        body = line.lstrip(" ")
        lead = len(line) - len(body)
        if (start + lead) not in block_starts:
            if style == "two" and lead % 4 == 0:
                body_lead = " " * (lead // 2)
            elif style == "tabs":
                body_lead = "\t" * (lead // 4) + " " * (lead % 4)
            else:
                body_lead = " " * lead
        else:
            body_lead = " " * lead
        pieces = []
        k = start + lead
        while k < stop:
            ch = text[k]
            if ch == " " and not inside[k] and k > start + lead and rng.random() < 0.5:
                pieces.append(" " * rng.randint(1, 3))
            else:
                pieces.append(ch)
            k += 1
        new = body_lead + "".join(pieces)
        if new.strip() and not inside[stop] and not (stop > 0 and inside[stop - 1] and stop < len(text) and inside[stop]) \
                and rng.random() < 0.3:
            new += " " * rng.randint(1, 3)
        out.append(new)
    result = "\n".join(out)
    if rng.random() < 0.3:
        result = result.replace("\n", "\r\n")
    return result


def check_variants(binary, programs, per_program, seed):
    tried = refused = 0
    for rel, data in programs:
        text = data.decode("utf-8")
        for k in range(per_program):
            rng = random.Random("%s:%d:%d" % (rel, seed, k))
            changed = variant(text, rng)
            if changed == text:
                continue
            status, out, err = run(binary, ["-"], changed.encode("utf-8"))
            if "it does not parse" in err:
                refused += 1  # the rewrite made a layout the engine refuses (tabs, for one); nothing to compare
                continue
            want = data.replace(b"\n", b"\r\n") if "\r\n" in changed else data
            if status != 0 or out != want:
                fail("variants", "%s (variant %d, seed %d): status %d, the result is not the program\n%s"
                     % (rel, k, seed, status, err))
                break
            tried += 1
    return tried, refused


def check_command(binary):
    work = Path(tempfile.mkdtemp(prefix="cufffmt-test-"))
    try:
        messy = b"if x>1 do:\n  print( x )\nend\n"
        tidy = b"if x > 1 do:\n    print(x)\nend\n"
        broken = b"print(1\n"
        (work / "a.cuff").write_bytes(messy)
        (work / "sub").mkdir()
        (work / "sub" / "b.cuff").write_bytes(tidy)
        (work / "sub" / "c.txt").write_bytes(messy)
        (work / "bad.cuff").write_bytes(broken)

        def expect(name, args, status, stdout=None, stdin=b"", err_has=None):
            got_status, out, err = run(binary, args, stdin, cwd=work)
            if got_status != status:
                fail("command", "%s: status %d, wanted %d\n%s" % (name, got_status, status, err))
            if stdout is not None and out != stdout:
                fail("command", "%s: wrong output %r" % (name, out[:200]))
            if err_has is not None and err_has not in err:
                fail("command", "%s: standard error lacks %r: %r" % (name, err_has, err[:300]))

        expect("print a file", ["a.cuff"], 0, tidy)
        expect("standard input", [], 0, tidy, messy)
        expect("standard input as -", ["-"], 0, tidy, messy)
        expect("--check finds the file", ["--check", "a.cuff", "sub"], 1, b"a.cuff\n")
        expect("--check on a formatted tree", ["--check", "sub"], 0, b"")
        expect("a file that does not parse", ["bad.cuff"], 2, b"", err_has="it does not parse")
        expect("a missing file", ["none.cuff"], 2, b"")
        expect("an unknown option", ["--wrong"], 2, err_has="unknown option")
        expect("-i with --check", ["-i", "--check", "a.cuff"], 2, err_has="cannot be used together")
        expect("-i on standard input", ["-i"], 2, stdin=messy, err_has="cannot be rewritten in place")
        expect("--version", ["--version"], 0)
        expect("--help", ["--help"], 0)
        expect("-- ends the options", ["--", "a.cuff"], 0, tidy)
        expect("two files to print", ["a.cuff", "sub/b.cuff"], 2, b"", err_has="files to print")
        expect("a directory of two files to print", ["."], 2, b"", err_has="files to print")

        before = (work / "sub" / "b.cuff").stat().st_mtime_ns
        expect("-i rewrites what changes", ["-i", "."], 2, b"")  # bad.cuff is reported
        if (work / "a.cuff").read_bytes() != tidy:
            fail("command", "-i did not rewrite a.cuff")
        if (work / "bad.cuff").read_bytes() != broken:
            fail("command", "-i changed a file that does not parse")
        if (work / "sub" / "c.txt").read_bytes() != messy:
            fail("command", "-i changed a file that is not .cuff")
        if (work / "sub" / "b.cuff").stat().st_mtime_ns != before:
            fail("command", "-i wrote a file whose text did not change")
        if any(p.name.endswith(".cufffmt.tmp") for p in work.rglob("*")):
            fail("command", "-i left a .cufffmt.tmp file behind")

        crlf = messy.replace(b"\n", b"\r\n")
        expect("CRLF is kept", ["-"], 0, tidy.replace(b"\n", b"\r\n"), crlf)
        doubled = messy.replace(b"\nend", b"\n\n  print(x)\nend").replace(b"\n", b"\r\r\n")
        expect("line ends converted twice become CRLF", ["-"], 0,
               b"if x > 1 do:\r\n    print(x)\r\n\r\n    print(x)\r\nend\r\n", doubled)
        bom = b"\xef\xbb\xbf"
        expect("a byte order mark is kept", ["-"], 0, bom + tidy, bom + messy)
        expect("blank lines at the end are removed", ["-"], 0, tidy, messy + b"\n\n  \n")
        expect("an empty program", ["-"], 0, b"", b"")

        (work / "a.cuff.cufffmt.tmp").write_bytes(b"in the way")
        (work / "a.cuff").write_bytes(messy)
        expect("a file in the way", ["-i", "a.cuff"], 2, err_has="in the way")
        if (work / "a.cuff").read_bytes() != messy or (work / "a.cuff.cufffmt.tmp").read_bytes() != b"in the way":
            fail("command", "a file in the way: a file was changed")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main():
    parser = argparse.ArgumentParser(description="Test cufffmt.")
    parser.add_argument("binary", help="the cufffmt to test")
    parser.add_argument("--variants", type=int, default=4, help="variants of each corpus program (default 4)")
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    binary = os.path.abspath(args.binary)
    if not os.path.exists(binary) and os.path.exists(binary + ".exe"):
        binary += ".exe"
    if not os.path.exists(binary):
        print("%s does not exist (build it with formatter/build.sh or formatter\\build.bat)" % args.binary, file=sys.stderr)
        return 2

    cases = check_cases(binary)
    programs = check_corpus(binary)
    tried, refused = check_variants(binary, programs, args.variants, args.seed)
    check_command(binary)

    print("cases %d, corpus %d programs, variants %d compared (%d did not parse)" % (cases, len(programs), tried, refused))
    for f in FAILURES:
        print("FAILED", f)
    print("formatter: %s" % ("ok" if not FAILURES else "%d failure(s)" % len(FAILURES)))
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
