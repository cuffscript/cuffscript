#!/usr/bin/env python3
"""Keeps the documentation in step with the code.

    python3 tools/docs.py generate   rewrite the generated parts of the docs from the code
    python3 tools/docs.py check      fail if anything is out of date or broken (what CI runs)

What it does, and why it exists: a number or a list that is written down by hand in a document goes stale the
moment someone changes the code. So the facts that live in the code are taken from the code:

  * Limits (engine/common/Limits.h), error codes (engine/common/ErrorCodes.h) and the library functions each
    `use DLC:<name>` provides are read out of the engine and written into the "generated" parts of the pages
    under docs/reference/. A generated part sits between
        <!-- BEGIN GENERATED: <id> -->  and  <!-- END GENERATED: <id> -->
    and is never edited by hand.
  * The command-line help of cuffc, cuffsh and cufffmt is embedded the same way.
  * ide/cuffide/functions.py, what the desktop IDE knows of the functions: their names, libraries and methods come from the
    engine, their parameters and descriptions from the tables of the reference.

and what is written by hand is checked against the code:

  * every library function must be mentioned on its library's page, and a page may not mention a function the
    library does not have;
  * every relative link and heading anchor in every Markdown file must resolve;
  * every example in a ```cuff block that is followed by an ```output block is run and its output compared; a
    ```cuff error E4-006 block must fail with that error; a ```cuff run block must succeed.

`check` needs a C++17 compiler (to ask the engine what it contains) and, for the examples and the help text,
the built binaries (`make`, `cli/build.sh`, `formatter/build.sh`). Without them it still does what it can and says what it skipped;
pass --require-binaries (CI does) to make that an error. Only the Python standard library is used.
"""
import argparse
import difflib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ENGINE = ROOT / "engine"
DOCS = ROOT / "docs"

PROBLEMS = []
NOTES = []


def problem(message):
    PROBLEMS.append(message)


def read(path):
    return Path(path).read_text(encoding="utf-8")


# ---------------------------------------------------------------------------------------------------------------
# Reading the code
# ---------------------------------------------------------------------------------------------------------------

def parse_limits():
    """Every constant in Limits.h that has an @limit or @internal comment block above it."""
    entries = []
    pending = None
    seen = set()
    for raw in read(ENGINE / "common" / "Limits.h").splitlines():
        line = raw.strip()
        m = re.match(r"//\s*@(limit|internal)\s+(.*?)(?:\s*\|\s*(E\d-\d{3}))?\s*$", line)
        if m:
            pending = {"kind": m.group(1), "title": m.group(2), "error": m.group(3), "text": []}
            continue
        if pending is None:
            continue
        if line.startswith("//"):
            pending["text"].append(line[2:].strip())
            continue
        if line.startswith("#") or not line:
            continue
        m = re.match(r"constexpr\s+[\w:<>\s]+?\s+(k\w+)\s*=", line)
        if m:
            name = m.group(1)
            if name not in seen:
                seen.add(name)
                pending["name"] = name
                pending["description"] = " ".join(pending["text"])
                entries.append(pending)
            pending = None
        else:
            pending = None
    return entries


def parse_error_codes():
    """(name, description) for every enumerator of ErrorCode, in order."""
    out = []
    for line in read(ENGINE / "common" / "ErrorCodes.h").splitlines():
        m = re.match(r"\s+([A-Z]\w+)\s*=\s*(\d+),\s*//\s*(.*?)\s*$", line)
        if m:
            out.append((m.group(1), m.group(3)))
    return out


def error_is_raised(name):
    """Whether any engine source raises the code (the rest are reserved numbers)."""
    pattern = re.compile(r"ErrorCode::" + name + r"\b")
    for path in list(ENGINE.rglob("*.h")) + [ROOT / "main.cpp"]:
        if path.name == "ErrorCodes.h":
            continue
        if pattern.search(read(path)):
            return True
    return False


def find_cxx():
    for candidate in [os.environ.get("CXX"), "c++", "g++", "clang++"]:
        if candidate and shutil.which(candidate):
            return candidate
    return None


def ask_engine(limits, error_names):
    """Compiles tools/introspect.cpp and returns its records, or None (with a note) if that is not possible."""
    cxx = find_cxx()
    if cxx is None:
        NOTES.append("no C++ compiler found (set CXX): skipped the checks that ask the engine what it contains")
        return None
    with tempfile.TemporaryDirectory() as tmp:
        inc = []
        for e in limits:
            inc.append('    emitLimit("%s", static_cast<unsigned long long>(cuff::limits::%s));' % (e["name"], e["name"]))
        for name in error_names:
            inc.append("    emitError(cuff::ErrorCode::%s, \"%s\");" % (name, name))
        Path(tmp, "limits_dump.inc").write_text("\n".join(inc) + "\n", encoding="utf-8")
        exe = str(Path(tmp, "introspect.exe" if os.name == "nt" else "introspect"))
        cmd = [cxx, "-std=c++17", "-O0", "-I", tmp, str(ROOT / "tools" / "introspect.cpp"), "-o", exe]
        if os.name == "nt":
            cmd += ["-lws2_32", "-lshell32"]  # the engine's sockets and command line, as Makefile.win links them
        done = subprocess.run(cmd, capture_output=True, text=True)
        if done.returncode != 0:
            problem("could not build tools/introspect.cpp:\n" + done.stderr[-2000:])
            return None
        ran = subprocess.run([exe], capture_output=True, text=True, encoding="utf-8")
        if ran.returncode != 0:
            problem("tools/introspect.cpp failed to run")
            return None
        return [line.split("\t") for line in ran.stdout.splitlines() if line]


# ---------------------------------------------------------------------------------------------------------------
# The generated parts
# ---------------------------------------------------------------------------------------------------------------

BANNER = "_This table is generated from {src} by `tools/docs.py`. Change the source, then run `python3 tools/docs.py generate`._"


def fmt_value(name, value):
    value = int(value)
    if "Ms" in name:
        return "{:,} ms".format(value)
    if re.search(r"Bytes|Budget", name):
        mib, kib = 1024 * 1024, 1024
        if value >= mib and value % mib == 0:
            return "{} MiB".format(value // mib)
        if value >= kib and value % kib == 0:
            return "{} KiB".format(value // kib)
        return "{:,} bytes".format(value)
    if value >= (1 << 20) and value % (1 << 20) == 0 and "Items" in name:
        return "{} Mi ({:,})".format(value // (1 << 20), value)
    return "{:,}".format(value)


def link_code(tag):
    return "[`%s`](errors.md#%s)" % (tag, tag.lower()) if tag else ""


def block_limits(limits, records):
    values = {r[1]: r[2] for r in records if r[0] == "limit"}
    rows = ["| Limit | Value | Raises | What it is |", "| :--- | ---: | :--- | :--- |"]
    for e in limits:
        if e["kind"] != "limit":
            continue
        rows.append("| %s | %s | %s | %s |" % (e["title"], fmt_value(e["name"], values[e["name"]]),
                                              link_code(e["error"]), e["description"]))
    return BANNER.format(src="`engine/common/Limits.h`") + "\n\n" + "\n".join(rows)


def block_internal(limits, records):
    values = {r[1]: r[2] for r in records if r[0] == "limit"}
    rows = ["| Value | Setting | What it is |", "| :--- | ---: | :--- |"]
    for e in limits:
        if e["kind"] != "internal":
            continue
        rows.append("| %s (`%s`) | %s | %s |" % (e["title"], e["name"], fmt_value(e["name"], values[e["name"]]), e["description"]))
    return BANNER.format(src="`engine/common/Limits.h`") + "\n\n" + "\n".join(rows)


def block_errors(descriptions, records):
    info = {r[2]: r for r in records if r[0] == "error"}
    out = [BANNER.format(src="`engine/common/ErrorCodes.h`")]
    category = None
    for name, text in descriptions:
        tag, _, cat, recoverable = info[name][1], info[name][2], info[name][3], info[name][4]
        if cat != category:
            category = cat
            out += ["", "### " + (cat if cat.endswith("s") else cat + "s"), "",
                    "| Code | Meaning | `or_else` can catch it |", "| :--- | :--- | :---: |"]
        note = "" if error_is_raised(name) else " _Reserved: never raised._"
        out.append("| <a id=\"%s\"></a>`%s` | %s%s | %s |" % (tag.lower(), tag, text.replace("|", "\\|"), note, "yes" if recoverable == "1" else "no"))
    return "\n".join(out)


def libraries(records):
    """The libraries in the order of the engine's table (dlcTable), which is the order introspect lists their functions in."""
    order = []
    for r in records:
        if r[0] == "fn" and r[1] not in order:
            order.append(r[1])
    return order


def functions_by_library(records):
    libs = {}
    for r in records:
        if r[0] == "fn":
            libs.setdefault(r[1], []).append(r[2])
    return libs


def methods_of(records):
    """{ (library, function): sorted method names } for the functions that can also be called on a value."""
    found = {}
    for r in records:
        if r[0] == "method":
            found.setdefault((r[4], r[2]), set()).add(r[1])
    return {key: sorted(names) for key, names in found.items()}


def block_function_index(records):
    libs = functions_by_library(records)
    builtins = [r[1] for r in records if r[0] == "builtin"]
    methods = methods_of(records)

    def method_cell(lib, name):
        names = methods.get((lib, name))
        return ", ".join("`%s`" % n for n in names) if names else ""

    rows = ["| Function | Library | Method |", "| :--- | :--- | :--- |"]
    entries = [(n, "always available", "builtins.md", method_cell("", n)) for n in builtins]
    for lib in libraries(records):
        for n in libs.get(lib, []):
            entries.append((n, "`DLC:%s`" % lib, "dlc/%s.md" % lib, method_cell(lib, n)))
    for n, where, page, method in sorted(entries):
        rows.append("| [`%s`](%s) | %s | %s |" % (n, page, where, method))
    return BANNER.format(src="the engine's library tables") + "\n\n" + "\n".join(rows)


def block_dlc_table(records):
    libs = functions_by_library(records)
    rows = ["| Library | Load it with | Functions | Reference |", "| :--- | :--- | ---: | :--- |"]
    for lib in libraries(records):
        rows.append("| %s | `use DLC:%s` | %d | [%s](%s.md) |" % (lib, lib, len(libs.get(lib, [])), lib, lib))
    return BANNER.format(src="the engine's library tables") + "\n\n" + "\n".join(rows)


def one_signature(forms):
    """The forms a page lists for one function as a single parameter list: `(text)` and `(text, flags)` are
    `(text [, flags])`."""
    text = forms[0]
    for longer in forms[1:]:
        inner = text[1:-1]
        extra = longer[1:-1]
        if not extra.startswith(inner):
            return None
        text = "(%s%s[%s])" % (inner, " " if inner else "", extra[len(inner):])
    return text


def plain_sentence(cell):
    """The first sentence of a table cell, without Markdown."""
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", cell.replace("\\|", "|"))
    text = re.sub(r"[`]|\*\*", "", text).strip()
    for end in re.finditer(r"(?<=[^.]\.)\s|;\s", text):
        if text.count("(", 0, end.start()) == text.count(")", 0, end.start()):
            text = text[:end.start()]
            break
    return text.rstrip(".;") + "."


def ide_functions(records):
    """The text of ide/cuffide/functions.py."""
    methods = methods_of(records)
    entries = {}
    for lib in libraries(records):
        for name in functions_by_library(records)[lib]:
            entries[name] = (lib, "dlc/%s.md" % lib)
    for r in records:
        if r[0] == "builtin":
            entries[r[1]] = ("", "builtins.md")
    rows = []
    for name, (lib, page) in sorted(entries.items()):
        forms, descriptions = [], []
        for line in read(DOCS / "reference" / page).splitlines():
            cells = re.split(r"(?<!\\)\|", line)
            found = re.findall(r"`%s(\([^`]*\))`" % name, cells[1]) if line.startswith("|") and len(cells) > 2 else []
            new = [form for form in found if form not in forms]
            if new:
                forms += new
                descriptions.append(plain_sentence(cells[2]))
        signature = one_signature(sorted(forms, key=len)) if forms else None
        if signature is None:
            problem("docs/reference/%s: no table gives the parameters of %s, or its forms do not extend one another" % (page, name))
            continue
        rows.append("    %s: (%s, %s, %s, %s)," % tuple(
            json.dumps(value, ensure_ascii=False) for value in (name, lib, signature, " ".join(methods.get((lib, name), [])), " ".join(descriptions))))
    return ("# Written by tools/docs.py from the engine's tables and the tables of docs/reference/. Change those, then run\n"
            "# `python3 tools/docs.py generate`.\n\n"
            "# name: (library, or \"\" for a built-in; parameters; names as a method, separated by spaces; description)\n"
            "FUNCTIONS = {\n" + "\n".join(rows) + "\n}\n")


def apply_ide_functions(records, write):
    path = ROOT / "ide" / "cuffide" / "functions.py"
    text = ide_functions(records)
    if path.exists() and read(path) == text:
        return
    if write:
        path.write_text(text, encoding="utf-8", newline="\n")
        print("updated ide/cuffide/functions.py")
    else:
        problem("ide/cuffide/functions.py is out of date; run: python3 tools/docs.py generate")


def run_help(binary):
    path = find_binary(binary)
    if path is None:
        return None
    done = subprocess.run([path, "--help"], capture_output=True, text=True, encoding="utf-8")
    text = (done.stdout or done.stderr).rstrip("\n")
    # The usage line prints the path the program was started with, which depends on where the repository is checked
    # out; keep only the program's name.
    text = re.sub(r"(Usage: )\S*?([^\s/\\]+?)(?:\.exe)?(?= )", r"\1\2", text)
    # A version number in the help would make every release look like out-of-date docs.
    text = re.sub(r"(Shell )\d+\.\d+\.\d+", r"\1<version>", text)
    return "```text\n" + text + "\n```"


def find_binary(name):
    # Only this platform's build: a checkout shared with WSL may hold a Linux binary beside the Windows one.
    path = {"cuffc": ROOT / "cuffc", "cuffsh": ROOT / "cli" / "cuffsh", "cufffmt": ROOT / "formatter" / "cufffmt"}[name]
    if os.name == "nt":
        path = path.with_suffix(".exe")
    return str(path) if path.exists() else None


def build_blocks(limits, descriptions, records):
    """{ (relative file, block id): text or None if it cannot be produced here }"""
    blocks = {}
    if records is not None:
        blocks[("docs/reference/limits.md", "limits-table")] = block_limits(limits, records)
        blocks[("docs/reference/limits.md", "internal-limits")] = block_internal(limits, records)
        blocks[("docs/reference/errors.md", "error-table")] = block_errors(descriptions, records)
        blocks[("docs/reference/functions.md", "function-index")] = block_function_index(records)
        blocks[("docs/reference/dlc/README.md", "dlc-table")] = block_dlc_table(records)
    blocks[("docs/reference/cuffc.md", "help-cuffc")] = run_help("cuffc")
    blocks[("docs/reference/cuffsh.md", "help-cuffsh")] = run_help("cuffsh")
    blocks[("docs/reference/cufffmt.md", "help-cufffmt")] = run_help("cufffmt")
    return blocks


def block_pattern(block_id):
    return re.compile(r"(<!-- BEGIN GENERATED: %s -->)(.*?)(<!-- END GENERATED: %s -->)" % (re.escape(block_id), re.escape(block_id)), re.S)


def apply_blocks(blocks, write, require_binaries):
    for (rel, block_id), text in blocks.items():
        path = ROOT / rel
        if not path.exists():
            problem("%s does not exist (it holds the generated block '%s')" % (rel, block_id))
            continue
        current = read(path)
        match = block_pattern(block_id).search(current)
        if not match:
            problem("%s has no <!-- BEGIN GENERATED: %s --> ... END block" % (rel, block_id))
            continue
        if text is None:
            msg = "%s: skipped block '%s' (needs a built binary)" % (rel, block_id)
            if require_binaries:
                problem(msg)
            else:
                NOTES.append(msg)
            continue
        updated = current[:match.start(2)] + "\n" + text + "\n" + current[match.end(2):]
        if updated != current:
            if write:
                path.write_text(updated, encoding="utf-8", newline="\n")
                print("updated", rel, "[" + block_id + "]")
            else:
                diff = "\n".join(list(difflib.unified_diff(current.splitlines(), updated.splitlines(), rel, rel + " (generated)", lineterm="", n=1))[:30])
                problem("%s is out of date (block '%s'); run: python3 tools/docs.py generate\n%s" % (rel, block_id, diff))


# ---------------------------------------------------------------------------------------------------------------
# Checks on what is written by hand
# ---------------------------------------------------------------------------------------------------------------

def check_library_pages(records):
    libs = functions_by_library(records)
    builtins = [r[1] for r in records if r[0] == "builtin"]
    pages = {lib: DOCS / "reference" / "dlc" / (lib + ".md") for lib in libraries(records)}
    for lib, page in pages.items():
        if not page.exists():
            problem("docs/reference/dlc/%s.md is missing" % lib)
            continue
        text = read(page)
        words = set(re.findall(r"[A-Za-z_][A-Za-z_0-9]*", text))
        for fn in libs.get(lib, []):
            if fn not in words:
                problem("docs/reference/dlc/%s.md does not mention the function %s" % (lib, fn))
        prefix = {"string": "str", "filesystem": "file"}.get(lib, lib)
        for word in sorted(words):
            if re.match(r"^%s_[a-z0-9_]+$" % prefix, word) and word not in libs.get(lib, []):
                problem("docs/reference/dlc/%s.md mentions %s, which %s does not provide" % (lib, word, "DLC:" + lib))
    page = DOCS / "reference" / "builtins.md"
    if page.exists():
        words = set(re.findall(r"[A-Za-z_][A-Za-z_0-9]*", read(page)))
        for fn in builtins:
            if fn not in words:
                problem("docs/reference/builtins.md does not mention %s" % fn)
    else:
        problem("docs/reference/builtins.md is missing")


def check_limit_duplicates(limits, records):
    """A limit's value is written down in one place (limits.md, generated). Anywhere else it would go stale."""
    values = {r[1]: r[2] for r in records if r[0] == "limit"}
    needles = {}
    for e in limits:
        v = int(values[e["name"]])
        shown = fmt_value(e["name"], v)
        candidates = {shown.split(" (")[0]}
        if v >= 1000:
            candidates.add("{:,}".format(v))
        for c in candidates:
            # bare small numbers are too common ("5") to be searched for; sizes with a unit, and long numbers, are not
            if re.search(r"\d\s?(MiB|KiB|Mi|ms)$", c) or ("," in c):
                needles.setdefault(c, e["title"])
    exempt = {"docs/reference/limits.md", "docs/CHANGELOG.md", "docs/internals/design-notes-archive.md"}
    generated = re.compile(r"<!-- BEGIN GENERATED.*?<!-- END GENERATED[^>]*-->", re.S)
    for path in markdown_files():
        rel = path.relative_to(ROOT).as_posix()
        if rel in exempt:
            continue
        text = generated.sub("", read(path))
        for needle, title in needles.items():
            for m in re.finditer(r"(?<![\w.,])" + re.escape(needle) + r"(?![\w,])", text):
                line = text[:m.start()].count("\n") + 1
                problem("%s:%d writes '%s', the value of the limit '%s'; say what it limits and link to docs/reference/limits.md instead" % (rel, line, needle, title))


def slugify(heading):
    """How GitHub turns a heading into an anchor."""
    text = re.sub(r"<[^>]+>", "", heading)
    text = re.sub(r"[`*]", "", text).strip().lower()
    text = re.sub(r"[^\w\- ]", "", text, flags=re.UNICODE)
    return text.replace(" ", "-")


def markdown_files():
    # .claude holds the worktrees of other checkouts, each a copy of these documents; .venv holds Python's packages.
    skip = {".git", ".claude", ".venv", "node_modules", "dist"}
    for path in ROOT.rglob("*.md"):
        if not any(part in skip for part in path.relative_to(ROOT).parts):
            yield path


def check_tables():
    """A table row with a different number of columns than its header is a stray `|` (inside code it still has to be written `\\|`)."""
    for path in markdown_files():
        rows, in_fence = [], False
        for number, line in enumerate(read(path).splitlines() + [""], 1):
            if line.startswith("```"):
                in_fence = not in_fence
            if not in_fence and line.startswith("|"):
                rows.append((number, len(re.findall(r"(?<!\\)\|", line))))
                continue
            for row_number, columns in rows:
                if columns != rows[0][1]:
                    problem("%s:%d: a table row has %d separators but its header has %d (write a literal pipe as \\|)"
                            % (path.relative_to(ROOT), row_number, columns, rows[0][1]))
            rows = []


def anchors_of(path, cache={}):
    if path not in cache:
        text = read(path)
        found = set(re.findall(r'<a id="([^"]+)"', text))
        counts = {}
        in_fence = False
        for line in text.splitlines():
            if line.startswith("```"):
                in_fence = not in_fence
            if not in_fence:
                m = re.match(r"#{1,6}\s+(.*?)\s*#*\s*$", line)
                if m:
                    slug = slugify(m.group(1))
                    n = counts.get(slug, 0)
                    counts[slug] = n + 1
                    found.add(slug if n == 0 else "%s-%d" % (slug, n))
        cache[path] = found
    return cache[path]


def check_versions():
    """The version is set in VERSION.txt. The engine (engine/Version.h) and npm/package.json keep copies that sync-version.py
    writes, and the changelog's top entry is the release."""
    header = re.fullmatch(r"(\d+\.\d+\.\d+)", read(ROOT / "VERSION.txt").strip())
    if not header:
        problem("VERSION.txt does not hold one line MAJOR.MINOR.PATCH")
        return
    copies = [
        ("engine/Version.h", r'kVersion\s*=\s*"([^"]+)"'),
        ("npm/package.json", r'"version"\s*:\s*"([^"]+)"'),
    ]
    for rel, pattern in copies:
        copy = re.search(pattern, read(ROOT / rel))
        if not copy:
            problem("could not read the version from %s" % rel)
        elif copy.group(1) != header.group(1):
            problem("VERSION.txt says %s but %s says %s (run: python3 sync-version.py %s)"
                    % (header.group(1), rel, copy.group(1), header.group(1)))
    top = re.search(r"^## v(\d+\.\d+\.\d+)", read(DOCS / "CHANGELOG.md"), re.M)
    if top and top.group(1) != header.group(1):
        problem("docs/CHANGELOG.md starts with v%s but VERSION.txt says %s" % (top.group(1), header.group(1)))


def check_links():
    link = re.compile(r"(?<!\!)\[[^\]]*\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)")
    for path in markdown_files():
        rel = path.relative_to(ROOT).as_posix()
        in_fence = False
        for number, line in enumerate(read(path).splitlines(), 1):
            if line.startswith("```"):
                in_fence = not in_fence
            if in_fence:
                continue
            for target in link.findall(re.sub(r"`[^`]*`", "", line)):
                if re.match(r"^[a-z][a-z0-9+.-]*:", target, re.I):
                    continue
                file_part, _, anchor = target.partition("#")
                dest = (path.parent / file_part).resolve() if file_part else path
                if file_part and not dest.exists():
                    problem("%s:%d links to %s, which does not exist" % (rel, number, target))
                elif anchor and dest.suffix == ".md" and anchor not in anchors_of(dest):
                    problem("%s:%d links to %s, but that page has no heading '%s'" % (rel, number, target, anchor))


FENCE = re.compile(r"^```([^\n]*)\n(.*?)^```[ \t]*$", re.S | re.M)


def check_examples(require_binaries):
    binary = find_binary("cuffc")
    if binary is None:
        msg = "cuffc is not built (run make): the examples in the docs were not run"
        if require_binaries:
            problem(msg)
        else:
            NOTES.append(msg)
        return
    ran = 0
    for path in markdown_files():
        text = read(path)
        rel = path.relative_to(ROOT).as_posix()
        blocks = [(m.group(1).strip(), m.group(2), text[:m.start()].count("\n") + 1, m.end()) for m in FENCE.finditer(text)]
        for index, (info, body, line, end) in enumerate(blocks):
            words = info.split()
            if not words or words[0] != "cuff":
                continue
            following = blocks[index + 1] if index + 1 < len(blocks) else None
            adjacent = following is not None and text[end:following[3]].strip().startswith("```output")
            expect_error = words[1:2] == ["error"]
            plain_run = words[1:2] == ["run"]
            if not (adjacent or expect_error or plain_run):
                continue
            ran += 1
            with tempfile.TemporaryDirectory() as work:
                Path(work, "main.cuff").write_text(body, encoding="utf-8", newline="\n")
                try:
                    done = subprocess.run([binary, "--no-network", "main.cuff"], cwd=work, capture_output=True, timeout=30)
                except subprocess.TimeoutExpired:
                    problem("%s:%d: the example timed out" % (rel, line))
                    continue
                out = done.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
                err = done.stderr.decode("utf-8", "replace").replace("\r\n", "\n")
            where = "%s:%d" % (rel, line)
            if expect_error:
                code = words[2] if len(words) > 2 else ""
                if done.returncode == 0 or ("[" + code + "]") not in err:
                    problem("%s: the example should fail with %s but %s" % (where, code, "succeeded" if done.returncode == 0 else "failed with: " + err.strip().splitlines()[0]))
            elif done.returncode != 0:
                problem("%s: the example failed: %s" % (where, err.strip().splitlines()[0] if err.strip() else "exit code %d" % done.returncode))
            elif adjacent:
                expected = following[1].rstrip("\n")
                if out.rstrip("\n") != expected:
                    problem("%s: the example's output differs\n  expected: %r\n  actual:   %r" % (where, expected, out.rstrip("\n")))
    print("ran %d documentation examples" % ran)


# ---------------------------------------------------------------------------------------------------------------

def check_dlc_lists():
    """A build leaves libraries out by name (EXCLUDE_DLC), and checks the names against the one list of them,
    engine/dlc/libraries.txt: it must be the libraries of engine/interpreter/NativeFunctions.h that can be left out, in the
    same order, and every build file must read it instead of keeping a copy of its own."""
    table = read(ROOT / "engine" / "interpreter" / "NativeFunctions.h")
    names = [n.lower() for n in re.findall(r"#ifndef CUFF_EXCLUDE_DLC_(\w+)\n", table)]
    if not names:
        problem("engine/interpreter/NativeFunctions.h: found no library that a build can leave out")
        return
    lines = re.findall(r"^DLC_NAMES = (.*)$", read(ROOT / "engine" / "dlc" / "libraries.txt"), re.M)
    if len(lines) != 1:
        problem("engine/dlc/libraries.txt: wanted one line 'DLC_NAMES = ...', found %d" % len(lines))
    elif lines[0].split() != names or lines[0] != " ".join(lines[0].split()):
        problem("engine/dlc/libraries.txt: the list is %s, but the engine's table is %s" % (lines[0], " ".join(names)))
    readers = {
        "Makefile": "engine/dlc/libraries.txt",
        "Makefile.win": "engine/dlc/libraries.txt",
        "android/jni/Android.mk": "engine/dlc/libraries.txt",
        "android/CMakeLists.txt": "engine/dlc/libraries.txt",
        "cli/build.sh": "engine/dlc/libraries.txt",
        "cli/build.bat": "engine\\dlc\\libraries.txt",
        "tests/run.sh": "engine/dlc/libraries.txt",
        ".github/workflows/build-and-test.yaml": "engine/dlc/libraries.txt",
    }
    copy = re.compile(r"\b" + r"\s+".join(map(re.escape, names[:3])) + r"\b")
    for rel, path in readers.items():
        text = read(ROOT / rel)
        if path not in text:
            problem("%s: does not read the list of libraries from %s" % (rel, path))
        if copy.search(text):
            problem("%s: has a list of libraries of its own; it reads engine/dlc/libraries.txt instead" % rel)
    # The three makefiles upper-case the names with the same function; one with a parenthesis missing fails only when
    # EXCLUDE_DLC is given, which an ordinary build never does.
    upper = {}
    for rel in ("Makefile", "Makefile.win", "android/jni/Android.mk"):
        m = re.search(r"^dlc_upper = (.*)$", read(ROOT / rel), re.M)
        upper[rel] = m.group(1) if m else None
    first = upper["Makefile"]
    if not first or first.count("(") != first.count(")"):
        problem("Makefile: dlc_upper is missing or its parentheses do not match")
    for rel, text in upper.items():
        if text != first:
            problem("%s: dlc_upper differs from the one in Makefile" % rel)


def check_engine_stands_alone():
    """The engine is the engine; the tools (cli/ for cuffsh, formatter/ for cufffmt, ide/) are built on it. A file in
    engine/ includes only files in engine/, so that the folder works on its own, copied anywhere. main.cpp (cuffc) may not
    include a file of a tool, so that it builds with the tools' folders gone. wasm/ builds the npm package, which carries
    the formatter: it may include formatter/ and nothing else of a tool."""
    sources = [ROOT / "main.cpp"] + sorted((ROOT / "engine").rglob("*.h")) + sorted((ROOT / "engine").rglob("*.cpp"))
    sources += sorted((ROOT / "wasm").glob("*.cpp"))
    for path in sources:
        tools = ("cli", "ide") if path.parent.name == "wasm" else ("cli", "ide", "formatter")
        for no, line in enumerate(read(path).splitlines(), 1):
            m = re.match(r'\s*#\s*include\s*"([^"]+)"', line)
            if not m:
                continue
            target = (path.parent / m.group(1)).resolve()
            try:
                first = target.relative_to(ROOT).parts[0]
            except ValueError:
                continue
            if path.relative_to(ROOT).parts[0] == "engine" and first != "engine":
                problem("%s:%d: includes %s, which is outside engine/; the engine must work with nothing but its folder"
                        % (path.relative_to(ROOT), no, m.group(1)))
            elif first in tools:
                problem("%s:%d: includes %s, a file of a tool; the engine and cuffc do not depend on the tools"
                        % (path.relative_to(ROOT), no, m.group(1)))


def main():
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="backslashreplace")  # a character the console cannot show is escaped, not fatal
    parser = argparse.ArgumentParser(description="Generate and check the documentation.")
    parser.add_argument("command", choices=["generate", "check"])
    parser.add_argument("--require-binaries", action="store_true", help="treat a missing cuffc/cuffsh/cufffmt or compiler as an error")
    args = parser.parse_args()
    os.chdir(ROOT)

    limits = parse_limits()
    descriptions = parse_error_codes()
    if not limits or not descriptions:
        problem("could not read the limits or the error codes from the engine headers")
    records = ask_engine(limits, [n for n, _ in descriptions])
    if records is None and args.require_binaries:
        problem("the engine could not be introspected (a C++ compiler is required)")

    apply_blocks(build_blocks(limits, descriptions, records), write=(args.command == "generate"), require_binaries=args.require_binaries)

    if records is not None:
        apply_ide_functions(records, write=(args.command == "generate"))

    if args.command == "check":
        if records is not None:
            check_library_pages(records)
        if records is not None:
            check_limit_duplicates(limits, records)
        check_versions()
        check_dlc_lists()
        check_engine_stands_alone()
        check_links()
        check_tables()
        check_examples(args.require_binaries)

    for note in NOTES:
        print("note:", note)
    if PROBLEMS:
        print("\n%d problem(s):" % len(PROBLEMS))
        for p in PROBLEMS:
            print(" -", p)
        return 1
    print("docs: ok" if args.command == "check" else "docs: generated")
    return 0


if __name__ == "__main__":
    sys.exit(main())
