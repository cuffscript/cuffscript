"""What a program declares: its outline, and the parameters of its functions. Nothing here needs a window."""

import re

from .language import KEYWORDS, blank_literals, scan_highlights


OUTLINE_BLOCK = re.compile(r"(?<![.\w])(?:do\s*:|end(?!\w))")
# A function's name comes after the type it returns, if it says one.
OUTLINE_FUNC = re.compile(r"^(?:(private|pure|async)\s+)*func\s+(?:[A-Za-z_]\w*\s+)?([A-Za-z_]\w*)")
OUTLINE_ELSE = re.compile(r"else\b")
OUTLINE_CLASS = re.compile(
    r"^class\s+([A-Za-z_]\w*)(?:\s+extends\s+([A-Za-z_]\w*))?"
)
OUTLINE_DECL = re.compile(
    r"^((?:(?:private|constant)\s+)*)([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*(?:=(?!=)|$)"
)
OUTLINE_NAMES = re.compile(r"^(constant\s*)?\[([^\[\]]*)\]\s*=(?!=)")  # `[TYPE NAME, ...] = value`
TYPE_AND_NAME = re.compile(r"([A-Za-z_]\w*)\s+([A-Za-z_]\w*)")
DECLARED = re.compile(
    r"^class[ \t]+(?P<class>[A-Za-z_]\w*)(?:[ \t]+extends[ \t]+(?P<parent>[A-Za-z_]\w*))?"
    r"|^(?P<indent>[ \t]*)(?:(?:private|pure|async)[ \t]+)*func[ \t]+(?:[A-Za-z_]\w*[ \t]+)?(?P<func>[A-Za-z_]\w*)[ \t]*\(",
    re.MULTILINE,
)
MODULE = re.compile(
    r"^[ \t]*use[ \t]+([A-Za-z_]\w*)[ \t]+from[ \t]+(?:\"([^\"\n]+)\"|'([^'\n]+)'|(\S+))", re.MULTILINE
)


def outline_symbols(source, spans):
    """Classes, functions, methods, constants, variables and fields of one source text.
    Strings and comments are blanked first, then `do:`/`end` pairs give the block depth:
    only top-level declarations and class members are listed. An `else` branch continues
    the block of its `if`, so its `do:` does not open a new one."""
    masked_lines = blank_literals(source, spans).split("\n")
    symbols, stack = [], []
    line_start = 0
    pending, statement_is_else, bracket = None, False, 0
    for number, masked in enumerate(masked_lines, 1):
        text = masked.strip()
        if bracket <= 0 and text:
            pending = None
            statement_is_else = OUTLINE_ELSE.match(text) is not None
            lead = len(masked) - len(masked.lstrip())
            top = stack[-1] if stack else None
            in_class = top is not None and symbols[top]["kind"] == "class"
            found = None
            inside = bool(stack) and not in_class  # of a function or another block, where nothing is listed
            match = None if inside else OUTLINE_FUNC.match(text)
            if inside:
                pass
            elif match:
                kind = "function" if not stack else "method" if in_class else None
                if kind:
                    opening = masked.find("(", lead + match.end(2))
                    signature = "" if opening < 0 else read_parameters(source, line_start + opening)
                    found = {
                        "kind": kind,
                        "name": match.group(2),
                        "detail": signature,
                        "col": lead + match.start(2),
                        "private": "private" in text[: match.start(2)].split(),
                    }
                else:
                    found = False
                pending = None
            else:
                match = OUTLINE_CLASS.match(text)
                if match:
                    if not stack or in_class:
                        found = {
                            "kind": "class",
                            "name": match.group(1),
                            "detail": (
                                f"extends {match.group(2)}"
                                if match.group(2)
                                else ""
                            ),
                            "col": lead + match.start(1),
                            "private": False,
                        }
                    else:
                        found = False
                else:
                    match = OUTLINE_DECL.match(text)
                    if (
                        match
                        and match.group(2) not in KEYWORDS
                        and match.group(3) not in KEYWORDS
                    ):
                        kind = (
                            None
                            if stack and not in_class
                            else "field" if in_class else "variable"
                        )
                        modifiers = match.group(1).split()
                        if kind == "variable" and "constant" in modifiers:
                            kind = "constant"
                        if kind:
                            found = {
                                "kind": kind,
                                "name": match.group(3),
                                "detail": match.group(2),
                                "col": lead + match.start(3),
                                "private": "private" in modifiers,
                            }
                    several = None if stack or match else OUTLINE_NAMES.match(text)
                    for pair in TYPE_AND_NAME.finditer(text, several.start(2), several.end(2)) if several else ():
                        symbols.append({
                            "kind": "constant" if several.group(1) else "variable",
                            "name": pair.group(2),
                            "detail": pair.group(1),
                            "col": lead + pair.start(2),
                            "private": False,
                            "line": number,
                            "end_line": number,
                            "parent": None,
                        })
            if found:
                found.update(
                    line=number,
                    end_line=number,
                    parent=top if (stack and in_class) else None,
                )
                symbols.append(found)
                if found["kind"] in ("class", "function", "method"):
                    pending = len(symbols) - 1
        for token in OUTLINE_BLOCK.finditer(masked) if "do" in masked or "end" in masked else ():
            if token.group().startswith("do"):
                if statement_is_else:
                    statement_is_else = False
                    continue
                stack.append(pending)
                pending = None
            elif stack:
                closed = stack.pop()
                if closed is not None:
                    symbols[closed]["end_line"] = number
        count = masked.count
        bracket = max(0, bracket + count("(") + count("[") + count("{") - count(")") - count("]") - count("}"))
        line_start += len(masked) + 1
    last = len(masked_lines)
    for index in stack:
        if index is not None:
            symbols[index]["end_line"] = last
    return symbols


def symbol_at(symbols, line):
    best = None
    for index, symbol in enumerate(symbols):
        if symbol["line"] <= line <= symbol["end_line"]:
            best = index
    return best


def shorten(text, limit):
    return text if len(text) <= limit else text[: limit - 1] + "…"


def read_parameters(source, opening):
    """The text from the bracket at `opening` to the one that closes it, on one line and without comments."""
    close = source.find(")", opening)
    piece = source[opening : close + 1]
    if close < 0 or re.search(r"[(\[{\"']|\bnote\b", piece[1:]):
        for length in (400, 4000):
            piece = source[opening : opening + length]
            spans = scan_highlights(piece)
            depth, end = 0, -1
            for position, char in enumerate(blank_literals(piece, spans)):
                depth += (char in "([{") - (char in ")]}")
                if depth == 0:
                    end = position
                    break
            if end >= 0:
                piece = piece[: end + 1]
                break
        for start, stop, tag in reversed(spans):
            if tag == "comment" and start < len(piece):
                piece = piece[:start] + piece[stop:]
    piece = re.sub(r"\s+", " ", piece)
    return re.sub(r" (?=\)$)", "", re.sub(r"^\( ", "(", piece))


def read_declarations(source):
    """({function: place}, {class: (parent, {method: place})}) of one text. A place is what _described reads the
    parameters from: only the ones that are shown are worth it."""
    functions, classes = {}, {}
    inside = None
    for match in DECLARED.finditer(source):
        name = match.group("class")
        if name:
            inside = classes[name] = (match.group("parent"), {})
        elif match.group("indent") and inside is not None:
            inside[1][match.group("func")] = (source, match.start(), match.end() - 1)
        else:
            functions[match.group("func")] = (source, match.start(), match.end() - 1)
    return functions, classes


def describe(place):
    """(parameters, the comment on the lines above) of a declaration."""
    if place is None:
        return "()", ""
    source, start, opening = place
    comment = []
    line = source.rfind("\n", 0, start)
    while line > 0 and len(comment) < 4:
        above = source.rfind("\n", 0, line)
        note = re.match(r"[ \t]*note:[ \t]*(\S.*)", source[above + 1 : line])
        if note is None:
            break
        comment.insert(0, note.group(1).strip())
        line = above
    return read_parameters(source, opening), shorten(" ".join(comment), 200)


def class_family(name, classes):
    """The class and those it extends, nearest first."""
    family = []
    while name in classes and name not in family:
        family.append(name)
        name = classes[name][0]
    return family


def find_constructor(name, classes):
    for owner in class_family(name, classes):
        if "init" in classes[owner][1]:
            return classes[owner][1]["init"]
    return None


def parameter_spans(parameters, optional):
    """Where each parameter is in the text of a parameter list. With `optional`, [ ] only marks what may be left out."""
    spans = []
    begin, depth, quote = 1, 0, None
    skip = " []" if optional else " "

    def close(end):
        first, last = begin, end
        while first < last and parameters[first] in skip:
            first += 1
        while last > first and parameters[last - 1] in skip:
            last -= 1
        if last > first:
            spans.append((first, last))

    position = 1
    while position < len(parameters):
        char = parameters[position]
        if quote:
            if char == "\\":
                position += 1
            elif char == quote:
                quote = None
        elif char in "\"'":
            quote = char
        elif char in "({" or (char == "[" and not optional):
            depth += 1
        elif char == ")" and depth == 0:
            close(position)
            break
        elif char in ")}" or (char == "]" and not optional):
            depth -= 1
        elif char == "," and depth == 0:
            close(position)
            begin = position + 1
        position += 1
    return spans


def loaded_libraries(source):
    lines = re.findall(r"^[ \t]*use[ \t]+(DLC:.*)", source, re.MULTILINE)
    return set(re.findall(r"DLC:([A-Za-z_]\w*)", " ".join(lines)))
