"""The words and signs of CuffScript, and a scan of a text for its colours. Nothing here needs a window."""

import bisect
import re

from .functions import FUNCTIONS


BRACKET_PAIRS = {"(": ")", "[": "]", "{": "}"}
CLOSING_BRACKETS = frozenset(BRACKET_PAIRS.values())
QUOTES = "\"'"
IDENTIFIER_START = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_"
IDENTIFIER_PART = IDENTIFIER_START + "0123456789"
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
WORD_TAGS = {**dict.fromkeys(TYPE_NAMES, "type"), **dict.fromkeys(KEYWORDS, "keyword")}
TOKEN = re.compile(
    r"""(?P<string>f?"[^"\\]*(?:\\[\s\S][^"\\]*)*(?:"|\\?\Z)|'[^'\\]*(?:\\[\s\S][^'\\]*)*(?:'|\\?\Z))"""
    r"""|(?P<pattern>p"[^"\\]*(?:\\[\s\S][^"\\]*)*(?:"[im]*|\\?\Z))"""
    r"|(?P<word>[A-Za-z_][A-Za-z_0-9]*)"
    r"|(?P<number>[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?)"
    r"|(?P<operator>->|\*\*|<=|>=|[<>=+\-*/%!~])"
)
OPENS_CALL = re.compile(r"[ \t\r\n]*\(")
PATH_AFTER = re.compile(r"[ \t]*(?![ \t\"'])(\S*)|[ \t]*")
END_OF_COMMENT = re.compile(r"(?<![A-Za-z_0-9])endnote(?![A-Za-z_0-9])")
WORD_IN_PLACE = {  # words that mean something only behind this, on one line, and are ordinary names elsewhere
    "as": re.compile(r"(?<![\w.])or_else[ \t]+$"),
    "by": re.compile(r"(?<![\w.])loop[ \t]+repeat[ \t][^\n]*~(?![^\n]*[\w\])][ \t]+by[ \t]+$)[^\n]*[\w\])][ \t]+$"),
}
USE_BEFORE = re.compile(r"(?<![\w.])use[ \t]+[A-Za-z_]\w*[ \t]+$")


def is_ident_start(char):
    return bool(char) and char in IDENTIFIER_START


def is_ident_part(char):
    return bool(char) and char in IDENTIFIER_PART


def blank_literals(source, spans=None):
    """The text with every string, pattern and comment blanked out, so that positions stay the same."""
    pieces, done = [], 0
    for start, end, tag in scan_highlights(source) if spans is None else spans:
        if tag in ("string", "pattern", "comment"):
            pieces.append(source[done:start])
            piece = source[start:end]
            pieces.append(re.sub(r"[^\n]", " ", piece) if "\n" in piece else " " * len(piece))
            done = end
    pieces.append(source[done:])
    return "".join(pieces)


def _comment_end(source, start):
    """Where the comment ends whose `note:` is at `start`."""
    length = len(source)
    cursor = start + 5
    while cursor < length and source[cursor] in " \t\r":
        cursor += 1
    if cursor < length and source[cursor] != "\n":
        newline = source.find("\n", cursor)
        return length if newline < 0 else newline
    closing = END_OF_COMMENT.search(source, min(cursor + 1, length))
    end = closing.end() if closing else length
    line_start = source.rfind("\n", 0, start) + 1
    if not source[line_start:start].strip():
        # after a comment that began a line, the rest of its last line is ignored
        newline = source.find("\n", end)
        end = length if newline < 0 else newline
    return end


def scan_highlights(source):
    """[(start, end, tag)] of what has a colour, in the order of the text."""
    spans = []
    add = spans.append
    search = TOKEN.search
    match = search(source)
    while match:
        start, end = match.span()
        kind = match.lastgroup
        if kind != "word":
            add((start, end, kind))
            match = search(source, end)
            continue
        word = match.group()
        before = source[start - 1 : start]
        if word == "note" and source[end : end + 1] == ":" and not is_ident_part(before):
            end = _comment_end(source, start)
            add((start, end, "comment"))
        elif before == ".":  # the name of a member, whatever the word is elsewhere
            if source[end : end + 1] == "(":
                add((start, end, "builtin" if word in METHODS else "function"))
        elif word in WORD_TAGS:
            add((start, end, WORD_TAGS[word]))
            if word == "from" and USE_BEFORE.search(source, max(0, start - 200), start):
                path = PATH_AFTER.match(source, end)
                end = path.end()
                if path.group(1):
                    add((path.start(1), end, "string"))
        elif word in WORD_IN_PLACE and WORD_IN_PLACE[word].search(source[source.rfind("\n", 0, start) + 1 : start]):
            add((start, end, "keyword"))
        elif OPENS_CALL.match(source, end):
            add((start, end, "builtin" if word in FUNCTIONS else "function"))
        match = search(source, end)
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


def tag_indexes(text, spans):
    """{tag: [first index, last index, first index, ...]} of the spans, which are in the order of the text, as Tk lists
    the ranges of a tag: two that touch are one."""
    by_tag, ends = {}, {}
    find = text.find
    line, line_start, next_start = 1, 0, find("\n") + 1 or len(text) + 1
    plain = not re.search("[\U00010000-\U0010ffff]", text)
    index = None if plain else line_index(text)
    for start, end, tag in spans:
        if plain:
            while start >= next_start:
                line, line_start, next_start = line + 1, next_start, find("\n", next_start) + 1 or len(text) + 1
            first = f"{line}.{start - line_start}"
            if end < next_start:
                last = f"{line}.{end - line_start}"
            else:
                last = f"{line + text.count(chr(10), start, end)}.{end - text.rfind(chr(10), 0, end) - 1}"
        else:
            first, last = index(start), index(end)
        if ends.get(tag) == start:
            by_tag[tag][-1] = last
        else:
            by_tag.setdefault(tag, []).extend((first, last))
        ends[tag] = end
    return by_tag


def tk_column(line_text, column):
    """Python column -> Tk column (a character outside the BMP is two columns in Tk)."""
    return column + sum(1 for char in line_text[:column] if ord(char) > 0xFFFF)
