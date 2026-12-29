"""Reading cuffc's error reports. Nothing here needs a window."""

import re


PROBLEM_HEADER = re.compile(
    r"^ERROR:\s*\[([A-Z]\d+-\d+)\]\s*(.*?)\s+at line (\d+), column (\d+)"
)
PROBLEM_CARET = re.compile(r"^\s*\|[ \t]*(\^+)[ \t]?(.*)$")
# A row of the backtrace under an error report (engine 6.2.0 and later):
#     line 4 in f: return parse_port("x")
#     line 6 in Server.init ('./lib.cuff'): self.port = parse_port(p) (and 3 more times)
#     line 8: print(f(0))
#     line 2 of './lib.cuff': start()
# A row without a file is in the program that was run; a file is named as the program named the module.
TRACE_ROW = re.compile(
    r"^ {4}line (\d+)(?: in [A-Za-z_][A-Za-z_0-9.]*)?(?: of '([^']+)'| \('([^']+)'\))?(?:: | \(|$)"
)


def parse_problems(text, returncode):
    """The engine reports the first syntax error, or every mistake that the check before a run finds, as
        ERROR: [E2-001] Syntax Error at line 1, column 8
          | ... source line ...
          |        ^ message
    Column is 1-based in characters; the carets give the length of the offending token.
    """
    if returncode == 0:
        return []
    lines = text.replace("\r\n", "\n").split("\n")
    problems = []
    for number, line in enumerate(lines):
        header = PROBLEM_HEADER.match(line)
        if not header:
            continue
        problem = {
            "code": header.group(1),
            "line": int(header.group(3)),
            "column": int(header.group(4)),
            "length": 1,
            "message": header.group(2),
            "hint": "",
        }
        seen_caret = False
        for follow in lines[number + 1 : number + 12]:
            if PROBLEM_HEADER.match(follow):
                break
            caret = None if seen_caret else PROBLEM_CARET.match(follow)
            if caret:
                seen_caret = True
                problem["length"] = len(caret.group(1))
                problem["message"] = caret.group(2).strip() or problem["message"]
                continue
            hint = re.match(r"\s*hint:\s*(.*)", follow)
            if hint:
                problem["hint"] = hint.group(1).strip()
        problems.append(problem)
    if not problems:
        first = next((line.strip() for line in lines if line.strip()), "")
        problems.append(
            {
                "code": "",
                "line": 1,
                "column": 1,
                "length": 1,
                "message": first or "The compiler rejected this code",
                "hint": "",
            }
        )
    return problems


def parse_error_header(line_text):
    match = re.search(
        r"\bat line\s+(\d+)\s*,\s*column\s+(\d+)", line_text, re.IGNORECASE
    )
    if not match:
        return None
    path_match = re.search(r"\bin\s+'([^']+)'", line_text)
    source_path = path_match.group(1) if path_match else None
    return int(match.group(1)), int(match.group(2)), source_path


def parse_trace_row(line_text):
    """(line, source path) for a backtrace row; the path is "current code" for the program that was run."""
    row = TRACE_ROW.match(line_text)
    if not row:
        return None
    return int(row.group(1)), row.group(2) or row.group(3) or "current code"


def extract_error_line(line_text, in_report=False):
    if in_report:
        row = parse_trace_row(line_text)
        if row:
            return row[0], None, row[1]
    parsed = parse_error_header(line_text)
    if parsed:
        return parsed
    snippet = re.match(r"\s*(\d+)\s*\|", line_text)
    if snippet and in_report:
        return int(snippet.group(1)), None, None
    return None
