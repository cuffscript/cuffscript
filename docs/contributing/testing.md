# Testing

There are four test suites and a documentation check. All of them run in CI; `.github/workflows/` says which on what.

| Suite | What it covers | Run it with |
| :--- | :--- | :--- |
| Engine and language | `tests/`: unit tests, success cases, error cases, the examples | `bash tests/run.sh` |
| Shell | `cli/tests/`: the interactive shell, on a real pseudo-terminal | `cli/tests/run_tests.sh` |
| Formatter | `formatter/tests/`: `cufffmt` on its own cases and on every program of the repository | `python3 formatter/tests/run.py formatter/cufffmt` |
| IDE | `ide/tests/`: saving, running and closing in the IDE's own window | `python3 ide/tests/run.py` |
| Documentation | Generated pages, links, the examples in the docs | `python3 tools/docs.py check` |

Build first: `make` for the first two, plus `cli/build.sh` for the shell tests and `formatter/build.sh` for the formatter's.

## Everything at once

```sh
bash run_all_tests.sh               # Linux, macOS
```

```powershell
powershell -File run_all_tests.ps1  # Windows
```

It builds `cuffc`, `cuffsh` and `cufffmt`, runs each suite of the table below in turn and ends with a table of the results. The names of suites run only those: `bash run_all_tests.sh engine docs`.

| Suite | Runs |
| :--- | :--- |
| `engine` | [The engine and language suite](#the-engine-and-language-suite) |
| `coverage` | [What the tests leave out](#what-the-tests-leave-out) |
| `shell` | [The shell suite](#the-shell-suite) |
| `formatter` | [The formatter suite](#the-formatter-suite) |
| `sandbox` | [The sandbox on random paths](#the-sandbox-on-random-paths) |
| `patterns` | [Patterns against Python](#patterns-against-python) |
| `libraries` | [The libraries against Python](#the-libraries-against-python) |
| `check` | [The check against runs](#the-check-against-runs) |
| `reference` | [Programs against a second interpreter](#programs-against-a-second-interpreter) |
| `depth` | [Very deep nesting](#very-deep-nesting) |
| `docs` | [The documentation checks](#documentation-checks) |
| `macos` | [The macOS compile check](#macos-without-a-mac) |

A suite whose Python packages are missing is **skipped**, not passed: the table says so, and how to install them. The Python of a `.venv` in the project root is used when there is one, or
the one that `PYTHON` names.

## The engine and language suite

`bash tests/run.sh` (Windows: `powershell -File tests\run.ps1`; the two print the same sections and summary) runs, in order:

| Section | Directory | A test is |
| :--- | :--- | :--- |
| Unit | `tests/unit/*.cpp` | A C++ file with a `main()`, compiled and run. Exit non-zero to fail; the last line of output is shown, and every line that begins with `SKIP`. |
| Cases | `tests/cases/<area>/` | `name.cuff` and `name.expected`; the output must match exactly. A program without a `.expected` file fails. |
| Errors | `tests/errors/<area>/` | `name.cuff` that must fail; `name.expected_code` holds how: the code of the first error it reports, with the exit status 1 (`E4-006`), or the status of a program that ends itself (`exit 5`). Each runs twice, the second time with `--no-check`: the [check before a run](../reference/check.md) finds many of them first, and the run has to raise the same error. |
| Examples | `examples/`, every program whose name starts with a digit | Output must match `name.expected`. |
| Example errors | `examples/error_cases/` | As the errors above. |
| `cuffc` command line | in the runners themselves | What `cuffc` does with a folder, a missing file, an empty file name, a name with Korean and a space, `--`, `-` (standard input), an unknown option and two scripts, and that `input()` reads standard input exactly as it was sent. |

Environment variables: `CUFFC` (the binary to test), `CXX` (the compiler for the unit tests), `UNIT_JOBS` (how many of them are compiled at the same time, the number of processors but at most 4 if it is not set) and `UNIT_FLAGS` (their
optimisation and extra flags). `run.sh` falls back to `gtimeout`, or to no timeout, where `timeout` is missing, as on a
stock macOS. `run.ps1` works on Windows PowerShell 5.1 and on PowerShell 7 on any operating system, decodes output as UTF-8,
normalises line endings and links the unit tests the way `Makefile.win` does. It sends a program's standard input byte for byte:
under Windows PowerShell 5.1 on a UTF-8 console, .NET would otherwise put a byte order mark in front of it.

### Adding a test

- **A unit test:** drop a `.cpp` with a `main()` into `tests/unit/`. It is compiled with `-I.` from the root, so include
  engine headers by path (`#include "engine/CuffEngine.h"`).
- **A success case:** pick the area the test is about (the list is in [`tests/README.md`](../../tests/README.md#areas)) and add
  `tests/cases/<area>/my_case.cuff`, then record the output after reading it once:
  `./cuffc tests/cases/<area>/my_case.cuff > tests/cases/<area>/my_case.expected`. Do not add a case whose output varies (random
  numbers, timestamps). A file a case loads, such as a module, goes in a `fixtures/` folder beside it; the runners never run
  that folder on its own.
- **An error case:** add `tests/errors/<area>/my_error.cuff`, run it, and write the code it prints into
  `tests/errors/<area>/my_error.expected_code` (for example `E4-006`).
- **Options** for the run of a case or an error case go in `my_case.args`. A success case about the text of an error that the check would report first has `--no-check` there.

### What the tests leave out

`python3 tests/coverage.py` asks the engine what it contains and fails when

- an error code the engine can raise is the expected code of no test (a unit test or an expected output that names the code
  counts too);
- a built-in or library function is called by no test or example, or a built-in method is never called as `.name(`;
- a production of the [grammar](../reference/grammar.md) is in no area of the map in `tests/README.md`, or the map names an
  area that has no tests.

A gap that cannot be closed (a code no script can reach) is written in `tests/coverage_exceptions.txt` with the reason, and the
checker then shows it as accepted. Add a new error code, function or grammar production together with its test, and run the
checker before sending a change. `--list` also prints the first tests that cover each item.

### What the unit tests are for

| File | Protects |
| :--- | :--- |
| `regex_test.cpp` | The pattern engine on its own, including what it skips: the places where what follows a repeat cannot begin, and the places it has already failed from; and the case of every letter, against a hash of the mappings in JavaScript. |
| `syntax_test.cpp` | The grammar, production by production, and the hints for spellings that are refused; that a file means the same with LF and CRLF, and that the time to read a program grows with its size and not its square. |
| `check_test.cpp` | The check before a run: every library function with every kind of value against its row in `check/Signatures.h`, programs that must not be refused, one program for each mistake with the code the run gives, texts that follow one another, and modules. |
| `classes_test.cpp` | The object model, and how errors become objects. |
| `builtins_test.cpp` | `input()`, `DLC:random`, and `str_upper` on bytes that are not whole characters. |
| `error_snippet_test.cpp` | The error report: the line, the caret and the text it is drawn from. |
| `phenomena_test.cpp` | What has been printed when an error ends a run. |
| `limits_test.cpp` | The limits, how they relate, and the native stack; that text which grows as it is written (JSON, CSV, a display, a replacement) is stopped at the string limit, and that a message quotes a long value cut short. |
| `memory_test.cpp` | Memory that runs out at any point: each allocation of a program, and of one that loads modules which fail, is refused in turn, and the host gets an `Outcome` with `E6-003`, no exception, and nothing left behind. |
| `dlc_guards_test.cpp` | Which addresses a request may reach, how a URL is read, and the filesystem sandbox. |
| `locale_test.cpp` | That a script means the same in every locale. |
| `threads_test.cpp` | One `Engine` on each of several threads; build it with `-fsanitize=thread`. |
| `embedding_test.cpp` | What a host does with an `Engine`. |
| `network_test.cpp` | `DLC:network` against a server in the test, one that answers before it has read the request included. |
| `text_test.cpp` | Finding and counting characters, `list_unique`, adding to texts and lists wherever they are, a list used as a queue, the first key of a map, and that their time grows with the size and not its square; and that a number of up to 768 digits and more is read as the nearest double, at the places halfway between two. |
| `item_vector_test.cpp` | What a list keeps its items in, against a `std::vector`, and as a host uses it. |
| `tasks_test.cpp` | Budgets, failures and host calls while tasks wait, and requests that overlap. |
| `hardware_test.cpp` | `DLC:hardware` from the host's side. |

## The shell suite

```sh
python3 -m venv .venv                                    # once; .venv/ is ignored by git
.venv/bin/pip install -r cli/tests/requirements.txt      # once
PYTHON=.venv/bin/python cli/tests/run_tests.sh [path/to/cuffsh] [--fuzz N]
```

A virtual environment is the portable way to install the two packages: Debian, Ubuntu and Homebrew mark their system Python as externally managed, and `pip install` into it is refused. With
the packages installed some other way, plain `cli/tests/run_tests.sh` is enough.

On Windows the same entry point is `powershell -File cli\tests\run_tests.ps1` (also PowerShell 7 on Linux and macOS). It
has two parts. The **native checks** need nothing but PowerShell and run everywhere: piped scripts, error text identical to
`cuffc`'s, Korean text and paths, the command-line flags, the resource limits, and a comparison of `cuffsh` with `cuffc` over every
script in the repository. The **interactive suites** below are the Python ones.

The interactive suites drive `cuffsh` on a real pseudo-terminal and feed what it prints into a terminal emulator (`pyte`), so they check what
a user would see on screen: wrapping, wide characters, cursor editing, paste, key protocols, terminal restore on exit and on
being killed, `input()`, piped use, and the command-line flags. A randomised test compares the screen with an independent model of
the layout, and a fuzzer sends random and malformed terminal input. The suite also runs every script in the repository through
both `cuffc` and `cuffsh`, as a file and on standard input, and requires the same text and the same exit status (this check is skipped when `cuffc` is not built, so build it first).

| Variable | Meaning |
| :--- | :--- |
| `PYTHON` | The interpreter to use (default `python3`). |
| `CUFFSH_TEST_SCALE` | Multiplies every wait, for a slow or heavily loaded machine. `run_tests.ps1 -TimeScale N` sets it. |
| `CUFFSH_TEST_HANG` | Seconds (default 300, times the scale) after which a suite that is still running stops and prints the line it was on. The fuzzer has that long for each of its trials. |

The harness (`cli/tests/harness.py`) is written for the differences between operating systems' pseudo-terminals: reading a pty
whose other end has closed raises an error on Linux and returns end-of-file on macOS, a write to such a pty fails on macOS but is
accepted on Linux, and a child is not yet reaped at the moment its pty closes. All three mean "the child is exiting", and the harness
waits for it and carries on; a test that checks an exit status must not look once and conclude the child is still running.
The harness never blocks on a write to the shell: while the pty takes no more input, it reads what the shell prints. A blocking
write of a large input (a 20 KB paste) waits for the shell to read it while the shell, drawing what it has read, waits for its
output to be read once the pty's output buffer is full, and both wait for ever; macOS's buffers are small enough for that to
happen on some runs and not others.

`cli/tests/requirements.txt` lists the Python packages (`-InstallDeps` installs them for `run_tests.ps1`). The interactive
suites need a Unix pseudo-terminal and assert Unix behaviour (the terminal modes `termios` reports, `SIGINT`, `SIGTERM` and
`SIGHUP`), so they run on Linux, macOS and WSL; `run_tests.ps1` reports them as not applicable on Windows, where the native
checks and the manual checklist it prints at the end cover the shell. CI runs the native checks on Windows
(`.github/workflows/repl-test.yaml`).

## The formatter suite

```sh
formatter/build.sh
python3 formatter/tests/run.py formatter/cufffmt [--variants N] [--seed S]
```

`run.py` needs only the Python standard library. It has four parts, and any failure makes the exit status 1:

| Part | What it requires |
| :--- | :--- |
| cases | Each `formatter/tests/cases/NAME.cuff` formats to `NAME.expected`, and `NAME.expected` is left as it is. |
| corpus | Every program under `examples/` and `tests/` that parses is already formatted, so the house style of the repository and the formatter's rules cannot drift apart. `formatter/tests/unformatted.txt` lists the programs left unformatted on purpose (a test of how the engine reads tabs, say); each must still format without a failed check, and one that is formatted after all must be taken out of the list. A file that does not parse (the error cases) must be refused with the engine's syntax error; a refusal by one of the [checks](../reference/cufffmt.md#how-a-result-is-checked) is a bug in the formatter. |
| variants | Each formatted corpus program is written again with other whitespace between its tokens: two-space or tab indentation, more spaces where there is one, spaces at the ends of lines, CRLF line ends. A small scanner finds the strings, patterns and comments first, and nothing inside them changes, nor a line that starts inside one, nor the indentation of a line that opens a block comment. Formatting a variant must give the program back. `--variants` sets how many per program (4 by default) and `--seed` gives other ones; the summary line says how many were compared and how many the engine refused to parse. |
| command | The options, the exit status, standard input, the refusal of several files without `-i` or `--check`, rewriting in place (only files that change, never one that does not parse or is not `.cuff`, nothing left behind), CRLF and a byte order mark kept, line ends that were converted twice, and a file in the way of the temporary file. |

A new test program that is not formatted fails the corpus part: run `cufffmt -i` on it. A change to the rules that is meant
to change the house style needs the same over the whole repository, and the expected files of `cases/` again.

## The IDE test

```sh
python3 ide/tests/run.py
```

`ide/tests/run.py` opens the IDE's window class (`cuffide.app`) and checks what shows only while it runs: that the editor gets the room
the terminal does not need, that a save which fails half way (a full disk) leaves the script as it was, that a program which prints
without end leaves the window answering and can be stopped, that all a program printed is shown, that closing the window while a
program runs leaves no temporary file, and that deleting a link removes the link and not what it leads to. It also checks what
typing does to the text (Enter, Undo, the clipboard, completion, shortcuts with Caps Lock on), the hint with a call's parameters and
the Insert menu, the outline, where the highlighting ends a comment and that the colours are right after an edit, going from problem to problem, copying one, and the quick fixes, and that the window has its picture and the cursor when it comes back from the taskbar. It hands keys to what the IDE binds to them, and gives it a clipboard of its own, so it
takes neither from whoever uses the computer. Two checks are about the sources: no two parts of the window define the same name, and what needs no
window can be loaded without Tkinter. Python stands in for `cuffc`, so nothing has to be built. It needs a display; on a server, run it under `xvfb-run -a`. It is not
part of `run_all_tests`: run it when you touch `ide/`.

## The WebAssembly module

```sh
make wasm && node wasm/tests/run.mjs      # needs the Emscripten SDK, and Node 20 or later
```

`wasm/tests/run.mjs` runs every program of `tests/` and `examples/` in the module of `npm/dist/` (or of the folder it is given), each in a module of its own with its files in
the virtual file system, and compares what it prints, or the code of its error, with what the native suite expects. Programs that need an option of `cuffc` are left out, since the module has no command line.
It also calls each function that the module exports, with and without the arguments that can be left out. It is not part of `run_all_tests` or CI, which have no Emscripten: run it when you touch `wasm/`, and before the package is published.

## Documentation checks

`python3 tools/docs.py check` verifies the documentation against the code and runs its examples. [Documentation](documentation.md#what-the-check-covers) lists what it looks at.

## Sanitizers

Leak detection is on: the engine frees cycles too ([memory](../internals/how-it-works.md#memory)), so a leak is a bug.

```sh
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
g++ -std=c++17 -O1 -g $SAN -DCUFF_VM_CHECK -o cuffc-asan main.cpp
CUFFC=./cuffc-asan UNIT_FLAGS="-O1 -g $SAN -DCUFF_VM_CHECK" bash tests/run.sh
```

The search for cycles normally runs after thousands of new values, so most tests never reach it. `-DCUFF_CYCLE_STRESS` makes it
run at nearly every step (in a program with many values alive, after one new value for every 32 alive, so that a test of
large collections still ends); with AddressSanitizer, a value it frees while something still uses it is reported at once:

```sh
g++ -std=c++17 -O1 -g $SAN -DCUFF_CYCLE_STRESS -o cuffc-stress main.cpp
CUFFC=./cuffc-stress UNIT_FLAGS="-O1 -g $SAN -DCUFF_CYCLE_STRESS" bash tests/run.sh
```

ThreadSanitizer is for the threads test, and for the tasks test, whose network part serves requests from threads of its own:

```sh
g++ -std=c++17 -O1 -g -fsanitize=thread -pthread -I. tests/unit/threads_test.cpp -o /tmp/threads && /tmp/threads
g++ -std=c++17 -O1 -g -fsanitize=thread -pthread -I. tests/unit/tasks_test.cpp -o /tmp/tasks && /tmp/tasks
```

The `Sanitizers` workflow runs the first two of these on every change to the engine or the tests; `Formatter Build and Test`
runs [the formatter suite](#the-formatter-suite) on a `cufffmt` built with the same flags. MinGW has no sanitizers, so neither is
available through `run.ps1`.

## The machine's other routes

The bytecode machine reaches the same result by more than one route, and an ordinary program takes mostly one of them.
Build switches turn another one on everywhere, so that the whole suite runs through it:

| Build | What it changes | Why it is tested |
| :--- | :--- | :--- |
| `-DCUFF_DYNAMIC_NAMES` | The compiler proves nothing about names: every variable is looked up at run time and its declared type is read from the register's meta. | In a normal build that route is only taken by a name the compiler cannot settle, such as a variable that one branch of an `if` declares. A mistake in it would otherwise show only in unusual programs. |
| `-DCUFF_VM_SWITCH` | The machine jumps between instructions through a `switch` and not through the addresses of labels. | It is the form a compiler other than GCC and Clang gets. |
| `-DCUFF_FAR_GLOBALS` | A statement of the top level reads and writes the program's variables with instructions of their own, and never takes one as an operand. | In a normal build that happens only when a variable's place in memory is more than 2 GB from the statement's registers. |
| `-DCUFF_VM_CHECK` | The machine checks at every instruction and every call what its fast paths take for granted ([the rules](../internals/bytecode.md#rules-for-changing-the-machine)). It also joins texts and lists, and walks the keys of maps, in the way that is otherwise kept for large ones. With `--no-check` it also notes what the [check before a run](../internals/check.md#keeping-it-honest) would refuse, and stops when such code works. | A broken assumption would otherwise show as memory that is not freed, or as an error reported at the wrong place. |

```sh
g++ -std=c++17 -O2 -DNDEBUG -DCUFF_DYNAMIC_NAMES -o cuffc-dynamic main.cpp
CUFFC=./cuffc-dynamic UNIT_FLAGS="-O2 -DCUFF_DYNAMIC_NAMES" bash tests/run.sh
g++ -std=c++17 -O2 -mfma -DNDEBUG -DCUFF_VM_SWITCH -DCUFF_FAR_GLOBALS -DCUFF_VM_CHECK -o cuffc-switch main.cpp
CUFFC=./cuffc-switch UNIT_FLAGS="-O2 -DCUFF_VM_SWITCH -DCUFF_FAR_GLOBALS -DCUFF_VM_CHECK" bash tests/run.sh
```

The [AddressSanitizer](#sanitizers) build has `-DCUFF_VM_CHECK` too.

The second build takes `-mfma` (or `-march=x86-64-v3`) as well. With it the compiler may join a product and a sum into one instruction
that rounds once, as it does for ARM without being asked, and a last digit then depends on the processor. No result may: where the engine adds to a product
it uses `arith::product` (`engine/common/Arithmetic.h`), which rounds first. An x86 processor from the last ten years or so has the instruction.

`tests/fuzz.py` compares two builds on random programs: each program is run with both, and the output, the error report and the
exit status must be the same. The programs are made to do what people rarely write on purpose: read a name that only one branch
declared, declare a name twice with two types in two blocks, assign through `with`, link globals, load a module into a block,
raise and catch at random, call with the wrong arguments.

```sh
python3 tests/fuzz.py ./cuffc ./cuffc-dynamic                       # 2000 programs
python3 tests/fuzz.py ./cuffc ./cuffc-asan --count 500 --seed 9000  # a release build against a sanitizer build
```

The programs run with `--no-check`, since the check would refuse most of them. `--old VERSION` leaves out what a build of that version does not have or does otherwise, to compare with one: before 8.1.0 names in brackets and `+=`, and before 8.0.0
also return types, handlers for one class of errors, loops with `by`, and constants that hold more than a number, a str or a boolean. Without a version it stands for 7.0.1.

A program on which the builds differ is written to `fuzz-failures/seed_<n>.cuff`, and `--seed <n> --count 1` makes it again. Run
the comparison after any change to `engine/bytecode/Compiler.h` or to `Interpreter::runLoop`, against the build from before the
change as well: two builds that should behave the same are the cheapest test there is of a change that is meant to change nothing.
The `Sanitizers` workflow runs both builds and both comparisons.

## The sandbox on random paths

```sh
python3 tests/sandbox_fuzz.py ./cuffc                           # 60 folder trees
python3 tests/sandbox_fuzz.py ./cuffc --count 3000 --seed 1000  # more of them
```

`tests/sandbox_fuzz.py` makes folders with links that lead out of the script's folder, in circles or nowhere, and runs a script that reads and writes there by paths full of `..`, with random
`--allow-read` and `--allow-write`. What it reached is compared with what Python's `os.path.realpath` says of the same paths. The unit tests hold the ways out that someone thought of; this is for the others, so run it with a larger `--count` after any change to
`engine/common/PathSandbox.h` or to how `DLC:filesystem` checks a path. It needs no packages. On Windows the links are junctions, which need no special rights.

A tree that differs is printed with its seed; `--seed <n> --count 1 --keep` makes it again and leaves it there to look at. `Build and Test` runs the 60 trees on Linux, macOS and Windows.

## Patterns against Python

```sh
python3 tests/regex_fuzz.py ./cuffc                                  # the default number of patterns and texts
python3 tests/regex_fuzz.py ./cuffc --count 20000 --seed 7           # more of them
python3 tests/regex_fuzz.py ./cuffc --reference ./cuffc-before       # and the same answers as another build
```

`tests/regex_fuzz.py` makes random patterns of every kind of token, set, choice, group, named capture, anchor and repeat, greedy and
lazy, writes each in CuffScript's syntax and in Python's, and asks both engines about random texts, some of them long and with
characters of several bytes, among them letters whose two cases differ in length, under every combination of the `i` and `m`
flags: whether the whole text fits, the first fit and its captures, every fit, their count, the pieces between them and the text
with them replaced. Both engines backtrack and try choices in
the same order, so their answers must be the same. Where the next search begins after an empty match is CuffScript's rule, which is
JavaScript's, applied to the fits Python finds. A case that runs out of the matcher's step, time or depth budget is counted and left
out. As many random telephone numbers, most of them nearly right, go to `[phone]` and to a second statement of its rule, written with
Python's `re` in the script; a change to the rule is made in both. It needs no packages.

`--reference` also runs the programs on another build and wants its output too: run it against the build from before any change to
`engine/regex/`. A case that differs is printed with both patterns, the text and the flags; `--keep` leaves the generated programs
behind. `Build and Test` runs the default number on Linux, macOS and Windows, and `Sanitizers` half of it on the sanitizer build.

## The libraries against Python

```sh
python3 tests/library_fuzz.py ./cuffc                          # the default number of rounds
python3 tests/library_fuzz.py ./cuffc --count 5000 --seed 7    # more of them
```

`tests/library_fuzz.py` asks the libraries for things that Python's standard library answers too, with random values: JSON there and back, CSV, hashes and encodings, `DLC:pack` against `struct`, dates from the year 1 to 9999 in random
zones, texts with characters of one to four bytes, numbers at the edges of what a `number` holds, lists and paths. Both have to give the same. Where CuffScript has a rule of its own (a letter whose capital form is two letters stays as it is, for example),
the script states the rule. Random numbers, the clock, files and the network are not in it.

What differs is printed with both answers and the seed of the run; the same `--seed` and `--count` make it again. Add a function here when Python has the like of it. `Build and Test` runs the default number on Linux, macOS and Windows, and `Sanitizers` a third of it on the sanitizer build.

## The check against runs

```sh
python3 tests/check_fuzz.py ./cuffc                          # the default number of programs
python3 tests/check_fuzz.py ./cuffc --count 20000 --seed 7   # more of them
python3 tests/check_fuzz.py ./cuffc --missed 5               # and five mistakes that only the run found
```

`tests/check_fuzz.py` makes programs that are right, or wrong in a few places, out of values of every type: at the top level, in a function and in a method. Every statement is reached and none is guarded, so a program that `cuffc --check` refuses has to fail with `--no-check`.
One that runs to its last line is a mistake of the check, and is printed. What only the run found is counted; that is no mistake, since the check reports what is certain. Add a form of a value to `FORMS`, and a wrong one to `WRONG`, with a change to `engine/check/`.

`Build and Test` runs the default number on Linux, macOS and Windows, and `Sanitizers` a part of it on the sanitizer build. The programs of `fuzz.py`, which have loops, handlers and modules around everything, test the check on [the checking build](#the-machines-other-routes).

## Programs against a second interpreter

```sh
python3 tests/reference_fuzz.py ./cuffc                           # 3000 programs
python3 tests/reference_fuzz.py ./cuffc --count 20000 --seed 5000 # more of them
```

Two builds of the engine that agree can be wrong together. `tests/reference_fuzz.py` has an interpreter of its own, in Python: it was written from the [language reference](../reference/language.md), shares no code with the engine and works
in the plainest way there is. It makes random programs with classes, handlers for one class of errors or for all, tasks, constants, `with`, `global`, places of any depth and, in half of them, modules that load each other, runs each with both, and wants the same output and the same end: the
code and the line of the error that nothing caught. So it finds a rule that the engine has wrong, and a sentence of the reference that says something else than the engine does.

A program on which the two differ is written to `reference-failures/seed_<n>.cuff`. The engine is not always at fault: the interpreter may have a rule wrong too, and then it is corrected against the reference. With a change to the language, add the new form
to the interpreter (`Reference`), to what writes programs down (`Writer`) and to what makes them (`Generator`). It covers the language and the built-in functions, not the libraries, which `library_fuzz.py` compares with Python's own.

On a build with `-DCUFF_VM_CHECK` the same programs test the [check before a run](../reference/check.md) as well: the build ends a program with `E9-001` when something works that the check would have refused. `Build and Test` runs the default number on
Linux and macOS and a part of it on Windows, and `Sanitizers` runs it on such a build.

## Texts that follow the code

```sh
g++ -std=c++17 -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -fsanitize-coverage=trace-pc -DCUFF_VM_CHECK -I. tests/coverage_fuzz.cpp -o coverage_fuzz
./coverage_fuzz program 60        # a minute of programs; the others: source, matching, data, response
./coverage_fuzz program 600 7     # ten minutes from another seed
```

The other tools make what their rules describe. `tests/coverage_fuzz.cpp` starts from the programs of the repository, changes them at random (a word, a line, the end of another program, a byte), and keeps each change that makes code run
which had not run before, or more often. The next changes start from those, so it works its way to places that nobody thought of. It needs GCC 12 or later, and nothing else: the compiler calls a function of the tool at every branch.

Most of the texts are wrong in some way, so what is wanted of them is what holds for every text:

| Target | A text is | What has to hold |
| :--- | :--- | :--- |
| `program` | A program, run as a whole, or in pieces in one engine with calls and changes of a host in between | No crash, no leak, nothing that the [checking build](#the-machines-other-routes) objects to |
| `source` | A program that is only read | LF and CRLF give the same syntax tree; what parses can be formatted, and stays as it is when it is formatted again |
| `matching` | A pattern and a text | `find`, `match`, `matches`, `count`, `find_all`, `split` and `replace_all` agree with one another |
| `data` | Text for JSON, CSV, times, `DLC:pack` and paths | What was read is written and read again as the same |
| `response` | The answer of an HTTP server, or an address | It is the same answer however the bytes arrive, and an address never leaves the request line |

A text that fails is written to `coverage-fuzz-failures/`, and `--file` tries it again. Run the target that fits after a change to the parser, the machine, the patterns, a library or the HTTP client; an hour finds more than a minute. The `Sanitizers`
workflow runs each for a minute and a half.

## Very deep nesting

```sh
python3 tests/depth.py ./cuffc                 # every program
python3 tests/depth.py ./cuffc --only tasks    # those with this in their name
```

Code that walks a nested thing by calling itself overflows the machine's stack when the nesting is deep enough, and the process ends without a report. `tests/depth.py` looks for such code in two ways: with lists, maps, objects and tasks that hold one another a
hundred thousand times over, which a program then shows, compares, copies, writes as JSON and lets go of, and with source text in which one construct stands inside another, or follows it, tens of thousands of times. Each program has to run to its last line, which prints `done`, or stop with an error that
says "too deep" or "too much" (`E2-008`, `E3-011`, `E4-017`, `E4-026`, or `E4-025` from JSON); any other error is a mistake in the test, since the program then never got deep.

A new kind of value goes into `MAKERS`, something that walks values into `USES`, and a new construct of the language into `programs()`. `Build and Test` runs it on Linux, macOS and Windows. It is not for a sanitizer build, whose calls take many times the stack.

## A reduced build

`make EXTRA_CXXFLAGS=-DCUFF_DISABLE_NETWORK` then `CUFFC=./cuffc bash tests/run.sh`: everything passes except the
`tests/errors/libraries/network_*.cuff` cases, which test the client that was left out.

A build that [leaves libraries out](building.md#leaving-libraries-out) is tested by telling the runner which ones it left out:

```sh
make -B EXCLUDE_DLC="network hardware"
EXCLUDED_DLC="network hardware" bash tests/run.sh
```

A test that stops because one of them is unknown (`use DLC:network` is `E5-004`, or `--hardware` is not an option) is counted as
left out, and every other test must pass exactly as in the full build. A unit test that names one of the libraries is not built.
The runner first checks that the binary really is without them, so a binary built without `EXCLUDE_DLC` cannot pass for one.
`Build and Test` runs this on Linux with every library that can be left out left out; `REPL Build and Test` builds `cuffsh` without `network` and `hardware`.

## macOS without a Mac

`tests/macos/compile.py` compiles and links `cuffc`, `cuffsh`, `cufffmt`, the embedding example and every unit test for macOS, for Apple silicon and
for Intel, on Windows or Linux. It uses [Zig](https://ziglang.org), whose C++ compiler is Clang with the macOS headers and libc++:

```sh
python3 -m pip install -r tests/macos/requirements.txt    # once, about 400 MB; or install Zig itself
python3 tests/macos/compile.py
```

It finds what a build on Linux cannot: an error in the `__APPLE__` code, a call or a header that only Linux has, an `#include` that only
libc++ needs, a function that macOS does not have. The first run takes several minutes, and needs the network only for installing Zig. Nothing is run, so it does not replace the
macOS runner of `Build and Test`, which runs the whole suite. Run it before a change to code that depends on the platform.

## Android without a device

A static Android build runs on Linux under QEMU's user-mode emulation, which is enough to run the whole suite on bionic, and on
32-bit ARM as well as 64-bit:

```sh
NDK=/path/to/android-ndk; B=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
$B/aarch64-linux-android29-clang++ -std=c++17 -O2 -DNDEBUG -static -o /tmp/cuffc-a64 main.cpp
printf '#!/bin/sh\nexec qemu-aarch64-static /tmp/cuffc-a64 "$@"\n' > /tmp/a64.sh && chmod +x /tmp/a64.sh
CUFFC=/tmp/a64.sh bash tests/run.sh
```

(`armv7a-linux-androideabi29-clang++` and `qemu-arm-static` for 32-bit ARM.) A static executable needs API level 29 or later, whose
thread-local storage bionic accepts. Two results are the emulation's, not the engine's: `libraries/dlc_datetime` shows an extra line,
`__bionic_open_tzdata: couldn't find any tzdata`, because the host has no Android time zone data, and a test that takes several
seconds natively can pass its 10-second limit under emulation.

## When CI fails and it passes for you

- Open the first failing step. The shell workflow prints the Python, `pyte`, `wcwidth`, compiler and `make` versions before it
  builds, which is the first thing to compare with your machine.
- A shell test that fails only on CI is usually timing. Re-run locally with `CUFFSH_TEST_SCALE=3`; if that passes, the runner is
  slow, and the workflow's own scale should be raised.
- A build that fails only on macOS is usually a missing `#include` that libc++ needs; see [Building](building.md#checking-a-build-the-way-ci-does).
- A failure that only appears on Windows is worth reproducing with a MinGW cross compiler under Wine before guessing.
