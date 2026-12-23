# `cufffmt`: the formatter

`cufffmt` rewrites CuffScript source in the house style of the examples, the tests and this documentation: four-space
indentation by block, one space around operators and after commas, no space inside brackets, and trailing comments
lined up. It changes only the whitespace between tokens. Every literal and every comment keeps its text, every line
stays on the line it was on, and each result is checked against the engine's own parser before it is written: a file
that the formatter cannot prove unchanged in meaning is reported and left as it is.

Build it with `formatter/build.sh` (Linux and macOS) or `formatter\build.bat` (Windows); see
[Building](../contributing/building.md). The Windows installer puts it beside `cuffc` and `cuffsh`, the IDE runs it for
**Edit > Format Document** ([the IDE](../guide/ide.md#editing)), and the npm package offers the same formatter as
`cuffFormat` ([the package's README](../../npm/README.md#api)). The [CuffScript extension for Visual Studio Code](https://github.com/cuffscript/cuffscript-vscode#formatting)
runs `cufffmt` for **Format Document** and format on save.

```cuff
func   area( number w,number h=2 )   do:
  if w*h>10    do:
        return  w*h-10  note: over the limit
  end
  return w*h
end
```

becomes

```cuff
func area(number w, number h = 2) do:
    if w * h > 10 do:
        return w * h - 10  note: over the limit
    end
    return w * h
end
```

## Options

<!-- BEGIN GENERATED: help-cufffmt -->
```text
Usage: cufffmt [options] [path ...]
Formats CuffScript source in the house style.

  path               a .cuff file, or a directory to search for .cuff files
  (no path, or -)    read standard input
  -i, --in-place     rewrite the files that change, instead of printing the result
  --check            change nothing; list the files that are not formatted
  -h, --help         show this help and exit
  --version          show the version and exit

Without -i or --check, the formatted text of one file is written to standard output.
A file that does not parse is reported and left as it is.
Exit status: 0 done, 1 --check found files to format, 2 an error.
```
<!-- END GENERATED: help-cufffmt -->

| Command | Effect |
| :--- | :--- |
| `cufffmt app.cuff` | prints the formatted text to standard output |
| `cufffmt < app.cuff` | the same, reading standard input |
| `cufffmt -i src/` | rewrites every `.cuff` file under `src/` that is not formatted |
| `cufffmt --check .` | prints the name of every file that would change, and changes nothing |

A directory is searched recursively for `.cuff` files, in sorted order; a link to a directory is not followed. Without
`-i` or `--check`, the formatted text is written to standard output, so only one input is accepted: two paths, or a directory
that holds more than one `.cuff` file, is an error (exit status 2) that asks for `-i` or `--check` instead, since the texts
of several files one after another could not be told apart.

With `-i`, a file whose text would not change is not written at all, so its modification time stays as it was. A file
that changes is replaced as a whole: the new text goes to a file beside it, `NAME.cufffmt.tmp`, which then takes the
original's place in one step (`ReplaceFileW` on Windows, which keeps the file's attributes and access rights, and
`rename` elsewhere, after copying the original's permissions), so the file holds either the old text or the new one. A
symbolic link is followed and the file it names is replaced. If a file named `NAME.cufffmt.tmp` is already there, the
file is not touched and an error is reported.

### Exit status

| Status | Meaning |
| :---: | :--- |
| 0 | done; with `--check`, every file is formatted |
| 1 | `--check` found at least one file that would change |
| 2 | an error: a file does not parse, cannot be read or written, or failed a check |

An error goes to standard error and does not stop the other files; the status is the highest one met. A file that does
not parse is reported with the engine's own error, as `cuffc` would print it:

```text
app.cuff: not formatted, it does not parse
[E2-001] Syntax Error at line 1, column 8
  |
1 | print(1
  |        ^ expected ')' to close function call (got end of file)
```

## Style rules

The rules change nothing but the whitespace between tokens and comments.

### What never changes

- **Line structure.** No line is joined to another or split, and blank lines between code are kept, however many there
  are. Every statement keeps its line number, so `err.line` and the line in an error message stay the same. Column
  numbers do change, as with any formatter.
- **Literals.** Strings, f-strings (with the expressions in their braces) and pattern literals with their flags
  (`p"[num]+"i`) keep their exact bytes, line breaks and spaces inside them included. A line that begins inside a
  multi-line string is not re-indented.
- **Comments.** The text of every comment is kept; only spaces at the ends of its lines are removed.
- **One-line bodies.** A body written on its header's line stays there: `if x is 1 do: print("one") end`,
  `func later() do: end`, `if ready do: else do: print("not yet") end`.
- **Line breaks inside brackets.** A list, map or call that spans lines keeps its line breaks; only the indentation of
  its lines changes.

### Indentation

Four spaces per level; tabs are replaced. The level comes from the blocks, not from the indentation as written:

- the lines of a body that follows a header ending in `do:` are one level deeper than the header;
- `end`, `else do:` and `else if ... do:` are at the level of their header, as is `end or_else do:`;
- the members of a class are one level inside it.

```cuff
class Counter do:
    number count = 0

    func step(number by = 1) do:
        if by < 0 do:
            fail "negative step"
        else do:
            self.count = self.count + by
        end
    end
end
```

A line that continues a bracket opened on an earlier line is one level deeper than the line the bracket was opened on;
a line that starts with the closing bracket is at the level of that opening line.

```cuff
list rows = [
    [1, 2],
    [3, 4],
]
```

Two rules come from how the engine reads indentation:

- When a block header spans lines and its `do:` ends a continuation line, the body is one level deeper than that line,
  which is two levels deeper than the header. The engine requires a body to be indented deeper than the line that ends
  with `do:`. Putting the closing bracket on a line of its own (`) do:`) keeps the body one level in.

  ```cuff
  if check(first,
      second) do:
          print("both")
  end
  ```

- Inside the target of an assignment (before its `=`), lines never move back to the left: `grid[index_of(` ... `)] = 1`
  keeps the closing line at the level of the lines before it. Less indentation there would stop the engine from
  recognising the statement as an assignment.

### Spaces within a line

| Rule | Example |
| :--- | :--- |
| one space around binary operators and `=` | `total = price * count + 1` |
| one space around word operators and keywords | `if x is not empty and y > 0 do:` |
| one space after a comma, none before | `f(a, b, c)` |
| no space inside brackets | `[1, 2]`, `{"a": 1}`, `f()` |
| no space before a call's or an index's bracket | `print(x)`, `xs[1]`, `f()[2]` |
| a space before a bracket that does not follow a value | `return (a + b)`, `in [1, 2]` |
| no space around `.` | `self.items.length()`, `super.init(name)` |
| `.name` in a `with` block is spaced like a value | `print(.length())`, `return .total` |
| no space after a sign or `!` | `-1`, `xs[-1]`, `!done`, `2 ** -1` |
| no space before a colon, one after | `{"a": 1}`, `do: print(1) end` |
| a library name touches its colon | `use DLC:math, DLC:json` |
| a module path is written without spaces | `use helpers from ./lib/v2` |
| a loop range is spaced | `loop repeat number i = 1 ~ 10 do:` |
| a slice is tight when both ends are a single value | `xs[2~4]`, `xs[-3~-1]` |
| otherwise a slice is spaced | `xs[2 ~ length(xs) - 1]` |

A minus is a sign when it does not follow a value: at the start of an expression, after an operator, a keyword, a comma
or an opening bracket. A word after `.` is a member name even when it is a keyword elsewhere (`m.end`,
`text.repeat(3)`), and is spaced as a value. A space before `:` is a syntax error in CuffScript, so a file written that
way does not parse and is not formatted.

### Comments

- A comment on a line of its own is indented to the level of the code around it. Before `end` or `else` that is the
  level of the body it closes; inside brackets it is the level of the bracket's lines.
- A comment after code is separated from it by two spaces. Comments after code on consecutive lines are lined up two
  spaces after the longest code among them. Widths are counted in display columns, so a line with Hangul or CJK text
  lines up as it is shown. A blank line, a line without such a comment, or a line that holds a multi-line string ends a
  group.

  ```cuff
  constant list SNAPSHOT = source  note: a frozen copy of source
  add 99 to source                 note: allowed; SNAPSHOT is still [1, 2, 3]
  list mine = copy(SNAPSHOT)       note: a copy is a new, mutable list
  ```

- A block comment (`note:` with nothing after it, up to `endnote`) moves as a whole: when its first line is re-indented,
  its other lines move by the same number of columns, never losing more than their own indentation.
- The text after `note:` is never re-spaced: `note:abc` stays as it is.

### Line ends and encoding

- A file written with CRLF line ends keeps them, and one written with LF keeps LF. The style is taken from the first line
  break, and every line break between lines follows it, so one that was converted twice (`\r\r\n`) becomes CRLF. Line breaks
  inside strings and patterns are kept as written.
- A UTF-8 byte order mark at the start is kept.
- Spaces and tabs at the ends of lines are removed, blank lines at the end of the file are removed, and the file ends with
  one line break. An empty file stays empty.

## How a result is checked

A formatter must never change what a program does. `cufffmt` does not rely on its rules being right: it proves each
result against the engine and refuses to write anything it cannot prove.

It is built from the engine's headers. It walks the text with the same state machine as the engine's tokenizer
(`engine/lexer/Tokenizer.h`), and every token is scanned by the engine's own functions for strings, f-strings, pattern
literals, numbers, words and operators. Where a token ends, what counts as a comment and which line a token belongs to
are therefore the engine's decisions. The text is divided into rows, one per line as the tokenizer reads it; a string,
pattern or block comment that spans lines belongs to the row it starts on. The formatter computes an indentation for each
row and the space between the pieces of a row, and never moves a piece to another row.

Every file then goes through these checks; a failure at any of them means nothing is written and the exit status is 2:

1. **The input parses.** The text is tokenized, lexed and parsed by the engine (`cuff::parseProgram`).
2. **The result parses** in the same way.
3. **The same tokens.** The two token streams are compared token by token: kind, text and pattern flags, the ends of
   statements included. Only the tokens that record changes of indentation (`INDENT`, `DEDENT`) may differ.
4. **The same syntax tree.** Both programs are printed with the engine's syntax-tree printer (`engine/debug/ASTPrinter.h`,
   the tree `cuffc --ast` shows), which leaves out positions, and the two printouts must be identical.
5. **Nothing but whitespace changed.** With every space, tab, carriage return and line feed removed, the input and the
   result must be the same text. This covers the comments, which the tokens and the tree do not contain.
6. **The result is stable.** Formatting the result again must give the same text, so a second run never changes
   anything.

The checks cost about twice the time of parsing the file.

## What it cannot do

- **Column numbers change.** A program that prints `err.column`, or an error message that names a column, may show
  another number after formatting.
- **Hard links.** Replacing a file gives it a new identity, so another hard link to the old file keeps the old text.
- **No reflowing.** Long lines are not wrapped and short ones are not joined: the engine allows a line break only in some
  places (inside brackets, after a comma or an opening bracket), and keeping lines keeps line numbers.
- **Unusual layouts.** Every layout the engine accepts is meant to be formatted, but the checks, not the rules, are the
  guarantee. If a layout leads the rules to a result that fails a check, the file is reported with the reason (for
  example `not formatted: the result would not parse`) and left unchanged. Such a report is a bug in the formatter; the
  file itself is valid.
