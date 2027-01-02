"""What can be changed in a text to mend a problem that cuffc reports. Nothing here needs a window."""

import difflib
import re

from .functions import FUNCTIONS
from .language import KEYWORDS, METHODS, TYPE_NAMES, blank_literals, scan_highlights
from .program import loaded_libraries, outline_symbols, read_declarations, symbol_at


NAME_PAIR = re.compile(r"(?<![\w.])([A-Za-z_]\w*)[ \t]+(?=([A-Za-z_]\w*))")
MOST_NAMES = 3


COUNTS_POSITIONS = re.compile(
    r"(?<![\w.])loop[ \t]+repeat[ \t]+\w+[ \t]+\w+[ \t]*=[ \t]*1[ \t]*~[ \t]*(length\([ \t]*(\w+)[ \t]*\))[ \t]*(?=do[ \t]*:)"
)


def advice_for(source):
    """What is no mistake, but may well do something else than it says, as problems with "advice" set: a loop over the
    positions of a list that can be empty, since `1 ~ 0` counts down."""
    masked = blank_literals(source)
    found = []
    for loop in COUNTS_POSITIONS.finditer(masked):
        name = re.escape(loop.group(2))
        before = masked[: loop.start()]
        # Nothing is said where the text shows that somebody thought of it, or that there is something in the list.
        if re.search(rf"\blength\([ \t]*{name}[ \t]*\)[ \t]*(?:is\b|[<>])|(?<![\w.])if[ \t]+!?{name}\b", before) or re.search(
            rf"(?<![\w.]){name}[ \t]*\+?=[ \t]*[\[\"][ \t]*[^\]\" \t]", source[: loop.start()]
        ):
            continue
        line_start = before.rfind("\n") + 1
        found.append(
            {
                "code": "",
                "line": before.count("\n") + 1,
                "column": loop.start(1) - line_start + 1,
                "length": len(loop.group(1)),
                "message": f"this loop runs twice when {loop.group(2)} is empty: it counts down, from 1 to 0",
                "hint": f"`{loop.group(1)} by 1` runs it only for what is there, and `loop each` visits the elements themselves",
                "advice": True,
            }
        )
    return found


def _fix(label, replace=None, library="", insert=None):
    """`replace` takes the place of the marked word, `library` gets a `use`, and `insert` is (line, text) of a new line."""
    return {"label": label, "replace": replace, "library": library, "insert": insert}


def _with_library(name, source):
    """The change of the marked word to `name`, which may be a function of a library that is not loaded."""
    library = FUNCTIONS[name][0] if name in FUNCTIONS else ""
    if library and library not in loaded_libraries(source):
        return _fix(f"Change to '{name}' and add 'use DLC:{library}'", replace=name, library=library)
    return _fix(f"Change to '{name}'", replace=name)


def _meant_word(word, code, hint):
    """What CuffScript has for a word of another language, when a hint says so and it goes in the same place."""
    if code == "E4-002":
        call = re.search(r"`(\w+)\((?:x|\.\.\.)\)`", hint)
        return call.group(1) if call and call.group(1) in FUNCTIONS else None
    if code == "E4-031":
        kind = re.search(r"\btype(?: is)? `(\w+)`", hint)
        return kind.group(1) if kind and kind.group(1) in TYPE_NAMES else None
    if code == "E4-001":
        if hint == "write `true` and `false`":
            return word.lower()
        value = re.search(r"\b(?:are|object is) `(empty|self)`$", hint)
        return value.group(1) if value else None
    return None


def _function_around(symbols, line):
    index = symbol_at(symbols, line)
    if index is None or symbols[index]["kind"] not in ("function", "method"):
        return None
    return symbols[index]


def _first_line_in(function, masked):
    """(line, indentation) for a new first statement of the function, or None when its body begins on the line of its `do:`."""
    depth = 0
    for number in range(function["line"], function["end_line"] + 1):
        text = masked[number - 1]
        opened = depth
        depth += sum(text.count(char) for char in "([{") - sum(text.count(char) for char in ")]}")
        header = re.search(r"(?<![.\w])do[ \t]*:", text)
        if header is None or (opened > 0 and depth > 0):
            continue
        if text[header.end() :].strip():
            return None
        below = next((row for row in masked[number : function["end_line"] - 1] if row.strip()), None)
        if below is None:
            own = masked[function["line"] - 1]
            return number + 1, own[: len(own) - len(own.lstrip())] + "    "
        return number + 1, below[: len(below) - len(below.lstrip())]
    return None


def _known_names(code, source, masked, symbols, line):
    """The names that the marked one may have been meant to be."""
    functions, classes = read_declarations("\n".join(masked))
    if code == "E4-002":
        return set(FUNCTIONS) | set(functions) | set(classes)
    if code == "E4-031":
        return TYPE_NAMES | set(classes)
    if code == "E4-033":
        members = {symbol["name"] for symbol in symbols if symbol["parent"] is not None}
        return set(METHODS) | members
    function = _function_around(symbols, line)
    if function is not None:
        rows = masked[function["line"] - 1 : function["end_line"]]
    else:
        inside = set()
        for symbol in symbols:
            if symbol["kind"] in ("class", "function", "method"):
                inside.update(range(symbol["line"], symbol["end_line"] + 1))
        rows = [row for number, row in enumerate(masked, 1) if number not in inside]
    text = "\n".join(rows)
    names = {
        name for word, name in NAME_PAIR.findall(text)
        if (word in TYPE_NAMES or word in classes) and name not in KEYWORDS
    }
    for listed in re.findall(r"(?<![\w.])global[ \t]+([\w, \t]+)", text):
        names.update(re.findall(r"[A-Za-z_]\w*", listed))
    return names


def fixes_for(problem, word, source, line):
    """The ways to mend `problem`, best first. `word` is the text it marks, and `line` the line where that is now."""
    if problem.get("advice"):
        return [_fix("Add 'by 1'", replace=word + " by 1")]
    if not re.fullmatch(r"[A-Za-z_]\w*", word):
        return []
    hint, code = problem["hint"], problem["code"]
    library = re.search(r"add 'use DLC:(\w+)'", hint)
    if library:
        return [_fix(f"Add 'use DLC:{library.group(1)}'", library=library.group(1))]
    if hint.startswith("did you mean"):
        return [_with_library(name, source) for name in re.findall(r"`(\w+)`", hint)]
    member = re.search(r"(?:written|read it as) `(\w+\.\w+)`|called as `(self\.\w+)\(", hint)
    if member:
        name = member.group(1) or member.group(2)
        return [_fix(f"Change to '{name}'", replace=name)]
    if re.search(r"call it: `\w+\(\.\.\.\)`|with parentheses", hint):
        return [_fix(f"Change to '{word}()'", replace=word + "()")]
    meant = _meant_word(word, code, hint)
    if meant:
        return [_with_library(meant, source)]
    spans = scan_highlights(source)
    masked = blank_literals(source, spans).split("\n")
    symbols = outline_symbols(source, spans)
    bridged = re.search(r"add 'global (\w+)'", hint)
    if bridged:
        function = _function_around(symbols, line)
        place = _first_line_in(function, masked) if function is not None else None
        if place is None:
            return []
        text = f"global {bridged.group(1)}"
        return [_fix(f"Add '{text}' to {function['name']}()", insert=(place[0], place[1] + text))]
    if code not in ("E4-001", "E4-002", "E4-031", "E4-033"):
        return []
    names = _known_names(code, source, masked, symbols, line) - {word}
    close = difflib.get_close_matches(word, sorted(names), n=MOST_NAMES, cutoff=0.7)
    return [_with_library(name, source) if code == "E4-002" else _fix(f"Change to '{name}'", replace=name) for name in close]
