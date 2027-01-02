# Source map

Where each part of the repository lives and what each file is for. [Architecture](architecture.md) explains how the parts fit together; this page is the index to use when you know what you want to change and need to know where. File sizes are not
listed because they change; the order is the order a program travels through the engine.

## The shape of the repository

| Path | Contents |
| :--- | :--- |
| `engine/` | The language engine: headers only, C++17, in the `cuff` namespace. |
| `main.cpp` | `cuffc`, the script runner. |
| `cli/` | `cuffsh`, the interactive shell, and its tests (`cli/tests/`). |
| `formatter/` | `cufffmt`, the formatter, and its tests (`formatter/tests/`). |
| `wasm/` | The Emscripten binding for the browser. |
| `npm/` | The npm package that ships the WebAssembly build. |
| `tests/` | The engine and language suite: unit tests, cases, error cases. |
| `examples/` | Runnable programs with expected output, error cases, and a C++ embedding example. |
| `tools/` | `docs.py` (the documentation generator and checker), `introspect.cpp` (what it asks the engine). |
| `docs/` | The documentation. |
| `.github/` | Workflows, issue and pull request templates. |
| `Makefile`, `Makefile.win` | The build for `cuffc` (and `cuffc.exe` with MinGW-w64). |
| `ide/` | The desktop IDE (`ide.py` and the package `cuffide`, Tkinter; see [below](#ide-the-desktop-ide)), its test (`ide/tests/`) and what PyInstaller builds it with; see [The IDE](../guide/ide.md). |
| `installer/` | The Windows installer's Inno Setup script; see [Building](../contributing/building.md#the-windows-installer). |
| `android/` | The Android build (NDK and CMake); see [its README](../../android/README.md). |
| `VERSION.txt` | The version of CuffScript; the installer and the IDE read it, and `engine/Version.h` and `npm/package.json` keep copies. |
| `sync-version.py` | Writes a release's version into `VERSION.txt` and its two copies. |

## `engine/`: the front end

The stages that turn source text into a syntax tree, in order. They are chained in one place, `parseProgram` at the end of `parser/Parser.h`, which the engine entry points, the shell and the module loader all use.

| File | What it does |
| :--- | :--- |
| `lexer/Tokenizer.h` | Turns source text into raw tokens: words, numbers (with their exponent), strings and f-strings and what each escape stands for, pattern literals, operators, comments, newlines and indentation. The cursor over the text skips a byte order mark. |
| `lexer/Lexer.h` | Classifies words as reserved words or identifiers and rejects a space before a `:`. |
| `parser/ParserCore.h` | The token cursor, error construction and the helpers shared by the parsers, among them the hint for a reserved word used as a name. |
| `parser/ExpressionParser.h` | Expressions by precedence, indexing, slicing, member access, method calls and `super` calls, `matches`, `isa` and `await`; literals, f-strings (with the true position of each embedded expression), pattern literals, list and map literals, `self` and `.name`. |
| `parser/Parser.h` | Every statement: declarations, assignments and `global` (with the type and place parsers they share), `add` and `remove`, `if` and `with`, the loops, `[async] [pure] func` with its parameters and default values, `class`, `use`, `or_else`, and the bodies of blocks; then the program, which also refuses two functions of one name. |
| `parser/ASTNodes.h` | The syntax tree node types, built so that a very deep tree can be destroyed without recursion. |
| `debug/ASTPrinter.h` | Prints tokens and the tree for `--ast`. |
| `debug/BytecodePrinter.h` | Prints compiled code for `--bytecode`, from the same table of instructions the machine is built from. |

## `engine/`: running a program

| File | What it does |
| :--- | :--- |
| `bytecode/Bytecode.h` | The instruction set (`CUFF_OPCODES`), the instruction format, what a compiled piece of code is (`Proto`), a register and its meta, and the table of top-level variables (`VarTable`). |
| `bytecode/Compiler.h` | Compiles a function, a top-level statement or a field's default value to bytecode: scopes and registers, what each name stands for, which type checks can be left out, loops, `with`, `or_else`, places, `await`. |
| `check/Checker.h` | [The check before a run](check.md): one walk over the syntax tree with the types that values can have, which reports what cannot work. |
| `check/Signatures.h` | What each library function takes and gives, for the check and for the hints about a function that is not there. |
| `interpreter/Interpreter.h` | The machine: frames and registers, the instruction loop, calls, classes and objects, tasks and the scheduler that runs them, modules, error handling (with the error that `fail` raises), budgets, the stack plan, and the operations a host uses (`call`, `readGlobal`, `writeGlobal`, `addNative`). By far the largest file. |
| `interpreter/Value.h` | The value type (number, string, boolean, list, map, match, pattern, object, empty), equality, display form, what makes a value part of a constant and what copies it out again (`ConstantMarker`), what a library function hands the machine to wait for (`Wait`), and the records that free cycles (`CycleHeap`). |
| `interpreter/ClassModel.h` | What the interpreter knows about a class (`ClassInfo`: parent, fields in layout order, methods with inherited ones merged) and the data of an object. |
| `interpreter/NativeFunctions.h` | Registers the built-ins and the table of libraries that `use DLC:` looks up. |
| `common/Text.h` | ASCII letter tests and case, UTF-8 helpers, the shared immutable string storage with cached code point counts (`StrData`), reading and writing a number, the case of letters in every script (`letters`), and terminal column widths; the same under every locale the host may have set. |
| `common/ItemVector.h` | What a list keeps its items in (`ItemVector`): a `std::vector` that also gives up its first item without moving the others. |
| `common/Ref.h` | The counted pointer behind every text, list, map, object, pattern and match (`Ref`), the count itself (`Counted`), and how a list or map that a host made with `std::make_shared` is kept (`HostShared`). |
| `common/NameInterner.h` | Turns identifier names into small numbers; a locked process-wide table. |
| `common/CodeRef.h` | A lambda passed to a function without a template or a copy. |
| `common/Arithmetic.h` | The floored remainder shared by `%` and `math_mod`, powers, and how a product and a sum are kept to the same digits on every processor. |
| `common/PathSandbox.h` | The containment check used for modules and files. |

## `engine/`: errors, limits and options

| File | What it does |
| :--- | :--- |
| `common/ErrorCodes.h` | Every error code, its one-line description, and which can be caught. The error catalogue is generated from it. |
| `common/CuffError.h` | The error classes the engine throws. |
| `common/ErrorFormat.h` | Turns an error into the report with the source line and caret, also when memory has run out. |
| `common/WordHints.h` | The hints for words of other languages (`null`, `len`, `for`), wherever such a word leads to an error. |
| `common/SourceText.h`, `Token.h` | Positions and the program text a position points into; the lists of signs and reserved words, the token types made from them, and the token. |
| `common/Limits.h` | Every limit the engine enforces. The limits page is generated from it. |
| `common/Attributes.h` | Compiler attributes (`CUFF_NOINLINE` and friends), the Windows macro guards, and the little the engine needs from the platform: the stack it runs on, sleeping, waiting on sockets. |
| `CuffEngine.h` | The public API, `Engine`: [C++ API](../reference/cpp-api.md). |
| `Version.h` | `kVersion`, the version (a copy of `VERSION.txt` that `sync-version.py` writes), and its three parts. |
| `EngineOptionsCli.h` | The list of command-line flags that fill the options, with their lines in `--help`, shared by `cuffc` and `cuffsh`. |

## `engine/`: patterns, libraries and the network

| File | What it does |
| :--- | :--- |
| `regex/RegexParser.h` | The pattern tree, and the parser that turns a pattern string into one: tokens, sets, groups, quantifiers, escapes. |
| `regex/RegexMatcher.h` | Matches a tree against text, with the step, time and recursion budgets. |
| `regex/RegexEngine.h` | Compiles patterns and exposes whole-text matching, `match`, `find`, `replace`, `split` and `count`; the value behind a `pattern` (`PatternData`: the compiled pattern with its source text and flags). |
| `dlc/DLCCommon.h` | Argument checking shared by every library (a bytes argument, a `str` or a list of numbers from 0 to 255, among them), number parsing for `to_number`, case mapping. |
| `dlc/libraries.txt` | The names of the libraries a build can leave out (`EXCLUDE_DLC`), read by every build file. |
| `dlc/MethodTable.h` | The one list of built-in methods: which function runs for `value.name(...)`, on which kinds of value, from which library. |
| `dlc/MathDLC.h`, `StringDLC.h`, `ListDLC.h`, `MapDLC.h`, `ConvertDLC.h`, `TimeDLC.h`, `DatetimeDLC.h`, `RandomDLC.h`, `JsonDLC.h`, `CsvDLC.h`, `HashDLC.h`, `PackDLC.h`, `PathDLC.h` | One library each: [`DLC:math`](../reference/dlc/math.md) and the others. `HashDLC.h` holds its own SHA-1, SHA-256, SHA-512, MD5 and CRC-32. |
| `dlc/HardwareDLC.h` | [`DLC:hardware`](../reference/dlc/hardware.md): checks what a script passes and what the host's functions give back; the parts themselves are the host's (`Engine::Options::hardware`). |
| `ProgramAllocator.h` | An `operator new` for programs that run scripts: quick for the small blocks of one thread. `cuffc` and `cuffsh` include it; the engine does not. |
| `WindowsCommandLine.h` | The command line of a Windows program as UTF-8 arguments, for `cuffc`, `cuffsh` and `cufffmt`. |
| `DesktopHardware.h` | What `--hardware` gives on a desktop or laptop computer: the battery and the temperature on Linux, the battery on Windows, and a beep (only the beep on macOS). `cuffc` and `cuffsh` reach it through `EngineOptionsCli.h`; a host may start from it. |
| `dlc/FilesystemDLC.h`, `NetworkDLC.h` | The two libraries that act on the outside world. |
| `net/HttpClient.h` | The plain-HTTP client behind `DLC:network`: a request is a state machine that advances whenever its socket is ready, so that tasks' requests overlap; also the blocked-address check. |

## `main.cpp`, `cli/`, `formatter/` and `wasm/`

| File | What it does |
| :--- | :--- |
| `main.cpp` | `cuffc`: reads the script (at most the source limit), parses the command line, runs or dumps the program, sets the exit status. On Windows it also reads the command line as UTF-16 and gives the console UTF-8 in both directions. It uses only `engine/`, never `cli/`. |
| `cli/main.cpp` | `cuffsh`: parses the shell's options and starts the loop. |
| `cli/Repl.h` | The read-evaluate-print loop and the `:` commands, over one long-lived `Engine`. |
| `cli/LineEditor.h` | The prompt editor: cursor movement, history, multi-line entries, paste. |
| `cli/Terminal.h`, `Platform.h`, `Text.h`, `Width.h`, `Interrupt.h`, `Banner.h` | Terminal setup and restore, platform differences, text sanitising, Ctrl+C handling and the banner. |
| `cli/build.sh`, `build.bat` | Builds `cuffsh` on Linux and macOS, and on Windows. |
| `formatter/Layout.h` | Reads the source into rows with the tokenizer's own scanning functions, and lays them out: the indentation of each row and the spaces between its pieces. |
| `formatter/Verify.h` | The checks a formatted text must pass before it is written: the same tokens, the same syntax tree, only whitespace changed, stable. |
| `formatter/main.cpp` | `cufffmt`: the options, the files and directories, printing, `--check` and rewriting in place. |
| `formatter/build.sh`, `build.bat` | Builds `cufffmt` on Linux and macOS, and on Windows. |
| `wasm/bindings.cpp` | `cuffRun`, `cuffCheck`, `cuffDump`, `cuffBytecode` and `cuffFormat` for the browser. |
| `wasm/tests/run.mjs` | Runs the programs of the suite in the built module, and calls its functions ([Testing](../contributing/testing.md#the-webassembly-module)). |

## `ide/`: the desktop IDE

`ide.py` starts it. The rest is the package `ide/cuffide/`, in two layers. The first needs no window: plain functions that take a text or a
path, and can be tried from any Python program.

| Path | What it does |
| :--- | :--- |
| `language.py` | The words and signs of the language, the scan that decides the colours, and blanking out strings and comments. |
| `program.py` | What a text declares: the outline, the functions and classes with their parameters. |
| `functions.py` | The functions of the engine and its libraries. Generated by `tools/docs.py`. |
| `reports.py` | Reading `cuffc`'s error reports. |
| `fixes.py` | What can be changed in a text to mend a problem that `cuffc` reports. |
| `files.py`, `text_search.py` | Names, links, copies and safe writes; searching a folder. |

The second is the window, one class put together from a class for each part (`app.CuffScriptIDE`). A part makes its state in `_init_<part>` and
its widgets in `_build_...`, and calls what it needs of another part on `self`.

| Path | Part |
| :--- | :--- |
| `app.py`, `window.py`, `engine.py`, `menus.py`, `theme.py`, `about.py` | Start and end, what Windows needs when the window comes back from the taskbar, finding `cuffc` and `cufffmt`, the menu bar and the keys, colours and fonts, Help > About |
| `sidebar.py`, `explorer.py`, `search.py`, `outline.py` | The side bar and its panels |
| `documents.py` | The open files: tabs, reading, saving |
| `editor.py`, `typing_helpers.py`, `editing.py`, `find.py` | The editor, what typing adds, the Edit menu, Find and Replace |
| `completion.py`, `hints.py` | Autocomplete and Insert, the parameters of a call |
| `runner.py`, `terminal.py`, `commands.py`, `error_links.py`, `problems.py`, `problem_list.py` | Running a program, the terminal and its commands, going from a report to its line; the Problems panel, the box at a problem and its quick fixes |

A new part is a file with a class that `app.py` adds to the list. What it works out without a window belongs in the first layer.

## `tests/`, `tools/` and `docs/`

| Path | What it does |
| :--- | :--- |
| `tests/run.sh`, `tests/run.ps1` | The runners for the engine and language suite. |
| `tests/unit/` | C++ unit tests, each a program with a `main()`: the grammar, the object model, the limits, threads and more. |
| `tests/cases/<area>/`, `tests/errors/<area>/` | Programs with the output they must print, and programs that must fail with a given code, grouped by the part of the language they are about. |
| `tests/cases/phenomena/` | One program for each behaviour in [Phenomena](../guide/phenomena.md); `tests/unit/phenomena_test.cpp` covers what a script cannot show about itself. |
| `tests/coverage.py` | Reports the error codes, functions, methods and grammar productions that no test touches. |
| `run_all_tests.sh`, `run_all_tests.ps1` | Builds and runs every suite; see [Testing](../contributing/testing.md#everything-at-once). |
| `tests/macos/compile.py` | Compiles and links every program for macOS with Zig, on Windows or Linux; see [Testing](../contributing/testing.md#macos-without-a-mac). |
| `tests/sandbox_fuzz.py` | Compares what `DLC:filesystem` reaches by random paths with `os.path.realpath`; see [Testing](../contributing/testing.md#the-sandbox-on-random-paths). |
| `tests/regex_fuzz.py` | Compares the pattern engine with Python's `re` on random patterns and texts; see [Testing](../contributing/testing.md#patterns-against-python). |
| `tests/library_fuzz.py` | Compares the libraries with Python's own on random values; see [Testing](../contributing/testing.md#the-libraries-against-python). |
| `tests/check_fuzz.py` | Compares the check before a run with runs, on random programs; see [Testing](../contributing/testing.md#the-check-against-runs). |
| `tests/reference_fuzz.py` | Compares `cuffc` with a second interpreter, written in Python from the language reference, on random programs; see [Testing](../contributing/testing.md#programs-against-a-second-interpreter). |
| `tests/depth.py` | Nests values and source text very deep and wants no crash; see [Testing](../contributing/testing.md#very-deep-nesting). |
| `tests/coverage_fuzz.cpp` | Changes programs, patterns, data and HTTP responses at random and follows the code that they reach; see [Testing](../contributing/testing.md#texts-that-follow-the-code). |
| `tests/fuzz.py` | Runs random programs on two builds of `cuffc` and reports where they differ; see [Testing](../contributing/testing.md#the-machines-other-routes). |
| `cli/tests/` | The shell suites: `run_tests.sh`, `run_tests.ps1`, the Python harness and tests. |
| `formatter/tests/` | The formatter suite: `run.py` and the expected results in `cases/`; see [Testing](../contributing/testing.md#the-formatter-suite). |
| `ide/tests/run.py` | The IDE test; see [Testing](../contributing/testing.md#the-ide-test). |
| `tools/docs.py` | Generates the tables in the documentation and checks it; see [Documentation](../contributing/documentation.md). |
| `tools/introspect.cpp` | A small program that prints what the engine knows about itself (the libraries and their functions, the built-in methods, the error codes and the limits), so the documentation check reads these from the engine. |
| `docs/guide/`, `docs/reference/`, `docs/internals/`, `docs/contributing/` | The four kinds of page; see [the documentation index](../README.md). |
