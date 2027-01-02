# `tests/`

The engine and language test suite. Run it with `bash tests/run.sh` (Linux, macOS) or `powershell -File tests\run.ps1` (Windows), after building `cuffc`; `run_all_tests` in the
project root runs this suite and all the others. [Testing](../docs/contributing/testing.md) says what each section does, how to add a test and what each unit test protects.

A folder called `fixtures/` holds files that a test loads (modules, for instance) and is never run on its own.

The runners also run the numbered programs in `examples/` (every one whose name starts with a digit), with their `.expected` output, and the programs in `examples/error_cases/`, with the codes in their `.expected_code` files.

`sandbox_fuzz.py` is run by itself too: it checks on random paths that `DLC:filesystem` reaches what it may and nothing else ([Testing](../docs/contributing/testing.md#the-sandbox-on-random-paths)). So is `regex_fuzz.py`, which gives random patterns and texts to the engine and to Python's `re` and wants the same answers ([Testing](../docs/contributing/testing.md#patterns-against-python)), `library_fuzz.py`, which does the same for the libraries ([Testing](../docs/contributing/testing.md#the-libraries-against-python)), `check_fuzz.py`, which compares the check before a run with runs ([Testing](../docs/contributing/testing.md#the-check-against-runs)), and `depth.py`, which nests everything very deep and wants no crash ([Testing](../docs/contributing/testing.md#very-deep-nesting)).

`fuzz.py` is not part of a run of the suite: it compares two builds of `cuffc` on random programs ([Testing](../docs/contributing/testing.md#the-machines-other-routes)).

Nor is `coverage_fuzz.cpp`, which changes texts at random and follows the code that they reach ([Testing](../docs/contributing/testing.md#texts-that-follow-the-code)).

Nor is `macos/`, which compiles everything for macOS on a machine that is not a Mac ([Testing](../docs/contributing/testing.md#macos-without-a-mac)).

## Areas

Both `cases/` and `errors/` are divided by the part of the language a test is about, so a test is found by what it checks, not by when it was written. The table says which part of the [grammar](../docs/reference/grammar.md) each area answers for; `python3 tests/coverage.py` reads it and fails if a production of the grammar belongs to no area.

<!-- coverage-map:begin -->
| Area | Grammar productions | What its tests cover |
| :--- | :--- | :--- |
| `syntax` | program, statement, simple_statement, block_statement, body, comment | Lines and layout: comments, literals, f-strings, one-line bodies, trailing commas, the spellings that are refused and the hint each one gets. |
| `values` | declaration, type, primary | The types, declarations and constants, truthiness, equality, number formatting, indexing of text, what a copy shares. |
| `operators` | expression, or_expr, and_expr, not_expr, comparison, additive, multiplicative, unary, power | Every operator, precedence, short-circuit evaluation and the errors an operator raises. |
| `collections` | place, assignment, unpacking, names, add, remove, postfix, list_literal, map_literal, map_entry | Lists and maps: indexing, slices, places to any depth, `add`, `remove`, assignment, names in brackets, the order of map keys. |
| `control` | if, loop | Decisions, the three loops, `stop` and `skip`, the round a loop works from. |
| `functions` | function, parameter, return, global, await_statement, call_args | Functions, defaults, typed parameters, `global`, `pure`, `async` and `await`, and what a call may do. |
| `errors` | or_else, fail | Errors as objects, `or_else` on one statement and on a block, `fail`, which errors can be caught, and what a message and its hint say. |
| `classes` | class, member, field, with, super_call | Classes, `extends`, `private`, `self` and `super`, `isa`, `with`, built-in methods, JSON. |
| `modules` | use, path | `use ... from`, `use DLC:`, loading once, paths and the root directory. |
| `text` | pattern, element, atom, token, set, one_of, group, named_group, quantifier | Patterns and the seven text functions, Unicode text. |
| `libraries` | — | The built-in functions and every `DLC:` library, in both the function and the method form. |
| `phenomena` | — | One program for each behaviour described in [Phenomena](../docs/guide/phenomena.md). The guide shows these programs word for word; `coverage.py` checks that they still match. |
| `limits` | — | What the engine refuses to do past a limit, and the error it gives. |
<!-- coverage-map:end -->

## What is covered

```sh
python3 tests/coverage.py          # what no test touches
python3 tests/coverage.py --list   # and, for the rest, the first tests that do
```

The checker asks the engine what it contains and reports an error code that no test expects, a library function that no program calls, a built-in method that is never called as `.name(`, and a grammar production that belongs to no area. A gap that cannot be closed is written in `coverage_exceptions.txt` with its reason. A change that adds an error code, a function or a production is not finished until this passes.
