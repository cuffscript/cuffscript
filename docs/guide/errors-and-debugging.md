# Errors and debugging

When a program cannot continue, CuffScript stops it and prints a report. This page explains how to read one, how to
recover from the errors a program can recover from, and what to reach for when you are hunting a bug.

## Reading an error report

```text
ERROR: [E4-006] Runtime Error at line 3, column 9
  |
3 | print(a / b)
  |         ^ division by zero
```

| Part | Meaning |
| :--- | :--- |
| `ERROR:` | Written by the program that ran the script (`cuffc` or `cuffsh`). |
| `[E4-006]` | The error code. The first digit is the kind of error; every code is described in the [catalogue](../reference/errors.md). |
| `Runtime Error` | The kind of error. |
| `at line 3, column 9` | Where it happened. Both start at 1, and the column counts characters, so it agrees with the marks even on a line with Korean text. |
| `3 \| print(a / b)` | The line itself, with its number. Tabs are kept and wide characters take two columns, so the marks line up in a terminal. |
| `^` | The part of the line the error is about: one `^` for a single character such as `/`, one for each character of a name, a number or a string. |
| `division by zero` | What went wrong, written beside the marks. |
| `hint:` | When there is one, a suggestion after a blank line. It is the last part. |

An error is written to standard error, and `cuffc` exits with status 1.

### Mistakes found before the program runs

A report that says `Check Error` comes before the program has done anything: the engine looked it through first and found code that cannot work. All
such mistakes are reported together:

```text
ERROR: [E4-001] Check Error at line 2, column 7
  |
2 | print(totl)
  |       ^^^^ undefined variable 'totl'

ERROR: [E4-010] Check Error at line 6, column 1
  |
6 | area(3)
  | ^^^^ area() expects 2 argument(s), got 1
```

The codes and the messages are those of a run. [The check before a run](../reference/check.md) says what it finds, why it stays silent about the rest, and how to run a program without it.

### Where an incomplete statement is reported

A statement that stops too early is reported on **its own line**, at the point where it ends, not on the line after:

```text
ERROR: [E2-001] Syntax Error at line 1, column 15
  |
1 | number total =
  |               ^ unexpected end of line in expression
```

A block that is never closed is reported at the end of the code, and the hint names the line that opened it, which is
usually where the mistake is:

```text
ERROR: [E2-001] Syntax Error at line 3, column 13
  |
3 |     print(x)
  |             ^ expected 'end' to close if statement (got end of file)

  hint: the block opened at line 2, column 1 has no matching 'end'
```

### Errors inside an imported file

An error in a function or statement that came from another file is drawn from **that file**, and the report names it:

```text
ERROR: [E4-006] Runtime Error in './lib/ratio.cuff' at line 3, column 17
  |
3 |     return base / n
  |                 ^ division by zero
```

If a module cannot be parsed, the report shows the `use` statement that loaded it and then the module's own line:

```text
ERROR: [E5-002] Module Error at line 1, column 1
  |
1 | use bad from ./lib
  | ^^^ failed to parse module './lib/bad.cuff': unexpected end of line in expression

  in './lib/bad.cuff' [E2-001] at line 1, column 15:
    |
  1 | number z = 1 +
    |               ^ unexpected end of line in expression
```

### Backtraces

An error inside a function also says which calls led to it, outermost last, each with its line:

```text
ERROR: [E4-006] Runtime Error at line 2, column 14
  |
2 |     return a / b
  |              ^ division by zero

  in divide, called from:
    line 5 in average: return divide(total, length(xs))
    line 7: print(average([]))
```

A method is shown as `Class.method`, a function from a module with its file, and a function that calls itself is one line with
the number of times (`(999 times)` when it ran out of depth). After the first 30 calls only the last 10 are kept, with the number
left out between them. An error at the top level has no backtrace: no call led to it. A task's error goes on from the `await` that
received it (each `await` of the same task has a backtrace of its own), and an error raised again with `fail err` keeps the calls it first came out of and goes on from the `fail`.

A handler sees the same calls in `err.backtrace`, a list with one map per call, innermost first: `function` (empty at the top level),
`file` (empty for the program itself), `line`, `column`, and `repeated`, how many times more the same call follows it.

```cuff
func check(number n) do:
    if n < 0 do:
        fail "negative"
    end
end
func load() do:
    check(-1)
end
load() or_else as Error err do:
    loop each map call in err.backtrace do:
        print(call["function"], call["line"])
    end
end
```

```output
check 3
load 7
 9
```

## Recovering with `or_else`

Errors raised while the program runs can be caught: the run-time errors (`E4-`), the module and sandbox errors (`E5-`), the errors a pattern raises
while matching (`E3-1`) and the errors the program raises itself with `fail` (`E7-`). Put an `or_else` block after the statement that may fail:

```cuff
number port = to_number("80a") or_else do:
    print("port is not a number, using 80")
    port = 80
end
print(port)
```

```output
port is not a number, using 80
80
```

The handler runs in its own scope, what the statement did before failing stays done, and an error inside the handler
is not caught by the same `or_else`.

### Looking at the error

`or_else as Error err do:` gives the handler the error as an object with a `message`, a `code`, the `line` and `column` where it happened, a `hint`, and the calls it came out of in `backtrace` (see [backtraces](#backtraces)):

```cuff
print(10 / 0) or_else as Error err do:
    print(f"{err.code} at line {err.line}: {err.message}")
end
```

```output
E4-006 at line 1: division by zero
```

The type decides which errors the handler is for. `Error` takes them all; a class of your own takes only the errors of that class, and every other one goes on
unchanged, so a handler for `NotFound` does not hide a division by zero:

```cuff
class NotFound extends Error do: end
func str lookup(map book, str key) do:
    if !contains(book, key) do:
        fail NotFound(key + " is not in the book")
    end
    return book[key]
end
print(lookup({"ann": "12"}, "bob")) or_else as NotFound e do:
    print(e.message)
end
```

```output
bob is not in the book
```

Use the code to decide what to do, and `fail err` inside the handler to pass an error you cannot deal with on to the caller. To raise an error of your own, write `fail "what went wrong"`, or `fail` an object of a class that `extends Error` to carry more details (see [errors are objects](../reference/classes.md#errors-are-objects)).

Syntax errors (`E1-`, `E2-`), errors in the syntax of a pattern (`E3-0`) and resource-limit errors (`E6-`) cannot be caught: they
mean the program or its budget has to change. The last column of the [catalogue](../reference/errors.md) says which codes can be caught. The full rules are in
the [language reference](../reference/language.md#8-errors-and-or_else).

An error can also be *prevented*: check `length` before indexing, `map_has_key` before reading a key, and
`file_exist` before reading a file.

## The errors you will meet first

| Code | What it usually means | What to do |
| :--- | :--- | :--- |
| [`E2-001`](../reference/errors.md#e2-001) | The program does not parse. | Read the message and the caret. Check for a missing `end`, a missing `do:`, a body that is not indented, a declaration without its `=` and value, or a string with no closing quote. |
| [`E2-010`](../reference/errors.md#e2-010) | A name declared a second time in the same function. | Assign to the first variable (`total = 2`) or choose another name. |
| [`E2-011`](../reference/errors.md#e2-011) | A variable with the name of a module, where `name.member` is read. | Give the variable another name. |
| [`E4-001`](../reference/errors.md#e4-001) | A variable that does not exist (yet). | Check the spelling, and that it was declared before this line, in a scope that can see it. |
| [`E4-002`](../reference/errors.md#e4-002) | A function that does not exist. | A library function needs its `use DLC:...` line first. |
| [`E4-005`](../reference/errors.md#e4-005) | A value of the wrong type, such as `"a" + 1`. | Convert explicitly with `to_str` or `to_number`. |
| [`E4-003`](../reference/errors.md#e4-003) | A change to a constant, or to a list, a map or an object that belongs to one, under whatever name. | Declare the value without `constant` if it changes, or change a copy made with `copy(...)`. |
| [`E4-004`](../reference/errors.md#e4-004) | A constant whose name is not in capitals. | Write the name in capitals, digits and underscores: `MAX_USERS`. |
| [`E4-006`](../reference/errors.md#e4-006) | Division or remainder by zero, or zero to a negative power. | Test the divisor first. |
| [`E4-007`](../reference/errors.md#e4-007) | Position `0`. | Positions start at 1; the last element is `-1`. |
| [`E4-008`](../reference/errors.md#e4-008) | A position outside a list or string. | Positions run from 1 to the length, or from -1 (the last) backwards. When the list may be empty, count with `1 ~ length(xs) by 1`. |
| [`E4-009`](../reference/errors.md#e4-009) | A map key that is not there. | Test with `map_has_key` first, or recover with `or_else`. |
| [`E4-010`](../reference/errors.md#e4-010) | The wrong number of arguments. | Compare the call with the function's parameters. |
| [`E4-016`](../reference/errors.md#e4-016) | `return` with a value at the top level of a program. | Put the code in a function, or show the value with `print`. |
| [`E4-033`](../reference/errors.md#e4-033) | A field or method the object's class does not have. | The message lists the fields of the class; check the spelling. |
| [`E4-034`](../reference/errors.md#e4-034) | A `private` member used outside its class. | Use it from a method of the class, or remove `private`. |
| [`E7-001`](../reference/errors.md#e7-001) | The program raised an error with `fail`. | Read the message it gave, and fix the condition that led to it, or catch it with `or_else`. |
| [`E4-017`](../reference/errors.md#e4-017) | Recursion that went too deep. | Make sure the recursion has a base case. |
| [`E4-020`](../reference/errors.md#e4-020) | The value does not have the type the variable was declared with. | Store a value of that type, or declare the variable `any`; a failed `find` or `match` gives `empty`, which only an `any` variable holds. |
| [`E4-045`](../reference/errors.md#e4-045) | A function returned something else than the type before its name says, or nothing. | Return a value of that type on every way through the function, or change the type. |
| [`E4-024`](../reference/errors.md#e4-024) | A position or count that is not a whole number, such as `list[1.5]`. | Round it first with `math_floor` or `math_round`. |
| [`E4-025`](../reference/errors.md#e4-025) | A value of the right type that a function does not accept, such as `to_number("abc")` or `math_sqrt(-1)`. | Check the value first, or recover with `or_else`. |
| [`E4-028`](../reference/errors.md#e4-028) | A network request that could not be completed. | The message says why (blocked address, no TLS, timeout). Catch it with `or_else`. |
| [`E5-001`](../reference/errors.md#e5-001) | A module file that cannot be found. | `use name from ./dir` loads `./dir/name.cuff`, relative to the script. |
| [`E5-005`](../reference/errors.md#e5-005) | A call into `DLC:network` or `DLC:filesystem` that the host switched off. | Run without `--no-network` or `--no-filesystem`, or do not call the library. |
| [`E3-001`](../reference/errors.md#e3-001) | A pattern with an unclosed `(`, or with a `<` that is not a named capture. | Close it, or escape the character as `\<` or `\(`. |
| [`E6-001`](../reference/errors.md#e6-001), [`E6-002`](../reference/errors.md#e6-002) | The run used up `--max-steps` or `--timeout`. | Look for a loop that never ends, or raise the budget. |

## Finding a bug

- **Print what you have.** `print(type_of(x), x)` settles most questions about a value.
- **Check without running.** `cuffc --check script.cuff` reports every mistake that can be seen in the text. Types help it: `func number total(list xs) do:` lets it follow what `total` gives.
- **See how the program was read.** `cuffc --ast script.cuff` prints the tokens and the syntax tree instead of running
  the script.
- **Bound a runaway program.** `--max-steps 100000` or `--timeout 2000` turns an endless loop into an error, so a
  broken program ends with a report instead of hanging.
- **Try a piece in the shell.** [`cuffsh`](../reference/cuffsh.md) keeps what you declared, so you can call a
  function with different arguments until it misbehaves. `:load file.cuff` runs a file in the session.
- **Check the type.** Many surprises are a value that is not what you think: `print(type_of(x))`. A `number` and a `str` are never equal, and `"5" + 1` is an error.
- **Reduce it.** Delete lines until the error stops, then put back the last one. A short program that shows the
  error is also what a bug report needs.

Reporting a bug in CuffScript itself is described in [Contributing](../../CONTRIBUTING.md).
