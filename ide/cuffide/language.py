"""The words and signs of CuffScript, and a scan of a text for its colours. Nothing here needs a window."""

import bisect
import re

from .functions import FUNCTIONS


BRACKET_PAIRS = {"(": ")", "[": "]", "{": "}"}
CLOSING_BRACKETS = frozenset(BRACKET_PAIRS.values())
QUOTES = "\"'"
IDENTIFIER_START = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_"
IDENTIFIER_PART = IDENTIFIER_START + "0123456789"
OPERATORS = (
    "->",
    "**",
    "<=",
    ">=",
    "<",
    ">",
    "=",
    "+",
    "-",
    "*",
    "/",
    "%",
    "!",
    "~",
)
KEYWORDS = {
    "constant",
    "global",
    "add",
    "remove",
    "if",
    "else",
    "loop",
    "repeat",
    "while",
    "each",
    "stop",
    "skip",
    "return",
    "fail",
    "await",
    "use",
    "from",
    "in",
    "to",
    "at",
    "do",
    "end",
    "note",
    "endnote",
    "func",
    "class",
    "extends",
    "with",
    "async",
    "pure",
    "private",
    "or_else",
    "self",
    "super",
    "is",
    "matches",
    "isa",
    "not",
    "and",
    "or",
    "true",
    "false",
    "empty",
}
TYPE_NAMES = {
    "any",
    "number",
    "str",
    "boolean",
    "list",
    "map",
    "match",
    "pattern",
    "object",
    "empty",
}
BUILTINS = {name for name, entry in FUNCTIONS.items() if not entry[0]}
LIBRARY_FUNCTIONS = set(FUNCTIONS) - BUILTINS
METHODS = {}  # the name after a dot: the functions it stands for
for _name, _entry in FUNCTIONS.items():
    for _method in _entry[2].split():
        METHODS.setdefault(_method, []).append(_name)
USE_BEFORE = re.compile(r"(?<![\w.])use[ \t]+[A-Za-z_]\w*[ \t]+$")


def is_ident_start(char):
    return bool(char) and char in IDENTIFIER_START


def is_ident_part(char):
    return bool(char) and char in IDENTIFIER_PART


def blank_literals(source, spans=None):
    """The text with every string, pattern and comment blanked out, so that positions stay the same."""
    chars = list(source)
    for start, end, tag in scan_highlights(source) if spans is None else spans:
        if tag in ("string", "pattern", "comment"):
            for index in range(start, end):
                if chars[index] != "\n":
                    chars[index] = " "
    return "".join(chars)


def scan_highlights(source):
    spans = []
    length = len(source)
    i = 0

    def add(start, end, tag):
        if tag and end > start:
            spans.append((start, end, tag))

    while i < length:
        start = i
        char = source[i]

        if source.startswith("note", i) and not is_ident_part(
            source[i - 1] if i else ""
        ):
            word_end = i + 4
            if word_end == length or not is_ident_part(source[word_end]):
                if word_end < length and source[word_end] == ":":
                    comment_start = i
                    cursor = word_end + 1
                    while cursor < length and source[cursor] in " \t\r":
                        cursor += 1
                    if cursor >= length or source[cursor] == "\n":
                        if cursor < length:
                            cursor += 1
                        end_marker = None
                        search_at = cursor
                        while search_at < length:
                            found = source.find("endnote", search_at)
                            if found < 0:
                                break
                            after = found + 7
                            if not is_ident_part(source[found - 1]) and not is_ident_part(
                                source[after : after + 1]
                            ):
                                end_marker = after
                                break
                            search_at = found + 7
                        i = end_marker if end_marker is not None else length
                        line_start = source.rfind("\n", 0, comment_start) + 1
                        if not source[line_start:comment_start].strip():
                            # after a comment that began a line, the rest of its last line is ignored
                            newline = source.find("\n", i)
                            i = length if newline < 0 else newline
                    else:
                        newline = source.find("\n", cursor)
                        i = length if newline < 0 else newline
                    add(comment_start, i, "comment")
                    continue

        if (
            char == '"'
            or char == "'"
            or (char == "f" and i + 1 < length and source[i + 1] == '"')
        ):
            is_fstring = char == "f" and i + 1 < length and source[i + 1] == '"'
            quote_at = i + 1 if is_fstring else i
            quote = source[quote_at]
            cursor = quote_at + 1
            while cursor < length:
                if source[cursor] == "\\":
                    cursor += 2
                    continue
                if source[cursor] == quote:
                    cursor += 1
                    break
                cursor += 1
            i = min(cursor, length)
            add(start, i, "string")
            continue

        if char == "p" and i + 1 < length and source[i + 1] == '"':
            cursor = i + 2
            while cursor < length:
                if source[cursor] == "\\":
                    if cursor + 1 < length:
                        cursor += 2
                    else:
                        cursor += 1
                    continue
                if source[cursor] == '"':
                    cursor += 1
                    break
                cursor += 1
            while cursor < length and source[cursor] in "im":
                cursor += 1
            i = cursor
            add(start, i, "pattern")
            continue

        if is_ident_start(char):
            cursor = i + 1
            while cursor < length and is_ident_part(source[cursor]):
                cursor += 1
            word = source[i:cursor]
            if i and source[i - 1] == ".":  # the name of a member, whatever the word is elsewhere
                called = source[cursor : cursor + 1] == "("
                add(start, cursor, ("builtin" if word in METHODS else "function") if called else None)
                i = cursor
                continue
            if word == "from" and USE_BEFORE.search(source, max(0, i - 200), i):
                add(start, cursor, "keyword")
                while cursor < length and source[cursor] in " \t":
                    cursor += 1
                i = cursor
                if source[cursor : cursor + 1] not in ('"', "'"):
                    while cursor < length and not source[cursor].isspace():
                        cursor += 1
                    add(i, cursor, "string")
                    i = cursor
                continue
            if word in KEYWORDS:
                tag = "keyword"
            elif word in TYPE_NAMES:
                tag = "type"
            else:
                next_cursor = cursor
                while next_cursor < length and source[next_cursor] in " \t\r\n":
                    next_cursor += 1
                if next_cursor < length and source[next_cursor] == "(":
                    tag = (
                        "builtin"
                        if word in BUILTINS or word in LIBRARY_FUNCTIONS
                        else "function"
                    )
                else:
                    tag = None
            add(start, cursor, tag)
            i = cursor
            continue

        if char in "0123456789":
            cursor = i + 1
            while cursor < length and source[cursor] in "0123456789":
                cursor += 1
            if (
                cursor + 1 < length
                and source[cursor] == "."
                and source[cursor + 1] in "0123456789"
            ):
                cursor += 1
                while cursor < length and source[cursor] in "0123456789":
                    cursor += 1
            # An exponent: 1e6, 2.5E-3, 4e+2.
            if cursor < length and source[cursor] in "eE":
                exp = cursor + 1
                if exp < length and source[exp] in "+-":
                    exp += 1
                if exp < length and source[exp] in "0123456789":
                    cursor = exp
                    while cursor < length and source[cursor] in "0123456789":
                        cursor += 1
            add(start, cursor, "number")
            i = cursor
            continue

        matched_operator = None
        for operator in OPERATORS:
            if source.startswith(operator, i):
                matched_operator = operator
                break
        if matched_operator:
            i += len(matched_operator)
            add(start, i, "operator")
            continue

        i += 1

    return spans


def line_index(text):
    """Return a function turning a character offset of `text` into a Tk 'line.column'.
    Tk counts a character outside the BMP (an emoji) as two columns, Python as one.
    """
    starts = [0]
    find = text.find
    position = find("\n")
    while position != -1:
        starts.append(position + 1)
        position = find("\n", position + 1)
    astral = [m.start() for m in re.finditer("[\U00010000-\U0010ffff]", text)]

    def index(offset):
        line = bisect.bisect_right(starts, offset) - 1
        column = offset - starts[line]
        if astral:
            column += bisect.bisect_left(astral, offset) - bisect.bisect_left(
                astral, starts[line]
            )
        return f"{line + 1}.{column}"

    return index


def tk_column(line_text, column):
    """Python column -> Tk column (a character outside the BMP is two columns in Tk)."""
    return column + sum(1 for char in line_text[:column] if ord(char) > 0xFFFF)
