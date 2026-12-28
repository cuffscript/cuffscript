# Architecture

CuffScript is a bytecode interpreter written as header-only C++17: a program is parsed into a syntax tree, compiled piece
by piece into instructions for a register machine, and run by that machine. Everything that defines the language is in
`engine/`; programs that use it (`main.cpp` for `cuffc`, `cli/` for `cuffsh`, `formatter/` for `cufffmt`, `wasm/` for
WebAssembly) are thin. The dependence goes one way: nothing in `engine/` includes a file outside it, so the folder works on
its own, copied into a host's tree, and the [documentation check](../contributing/documentation.md#what-the-check-covers)
fails on an include that breaks this.

## From text to a running program

```text
 source text
     |  makeSourceRef                       common/SourceText.h
     v
 SourceRef --------------------------------------------------------.
     |  Tokenizer      characters -> tokens, INDENT/DEDENT/NEWLINE   |  every stage that
     v                 lexer/Tokenizer.h                              |  can fail raises a
 raw tokens                                                           |  CuffError whose
     |  Lexer          keywords, colon rules       lexer/Lexer.h      |  location points
     v                                                              |  into the SourceRef
 tokens                                                               |
     |  Parser         tokens -> Program (AST)             parser/    |
     v                 each FunctionDecl remembers its SourceRef      |
 Program  <-- parseProgram() chains the three stages    parser/Parser.h
     |  Checker        mistakes that are certain are reported      check/
     v                 before anything runs
     |  Compiler       a function, or one statement of the top     bytecode/
     v                 level, becomes bytecode when it is first needed
 bytecode
     |  Interpreter    the machine that runs it          interpreter/
     v
 output, or a CuffError ------> renderErrorWithSnippet() --> the report text
```

| Folder | Contents |
| :--- | :--- |
| `engine/common/` | Shared vocabulary: tokens, locations, the error type and its codes, limits, text helpers, the path sandbox, the platform layer. |
| `engine/lexer/` | `Tokenizer.h` scans characters into tokens and turns indentation into block tokens; `Lexer.h` classifies words as keywords and checks the rules for colons. |
| `engine/parser/` | The expression parser and the statement parsers, over a shared `ParserCore`. The AST types are in `ASTNodes.h`. |
| `engine/bytecode/` | The instruction set and what compiled code is, and the compiler from syntax tree to bytecode. |
| `engine/check/` | [The check before a run](check.md), and the table of what every library function takes and gives. |
| `engine/interpreter/` | The machine that runs bytecode, the values, classes and objects, the native function table, and the module loader. |
| `engine/regex/` | The pattern language: parser, AST and matcher with step, time and recursion budgets. |
| `engine/dlc/` | The libraries behind `use DLC:...`. One header per library. |
| `engine/net/` | The plain-HTTP client used by `DLC:network`. |
| `engine/debug/` | The printers behind `cuffc --ast` and `cuffc --bytecode`. |

## The entry points

- `parseProgram()` (`engine/parser/Parser.h`) is the only place the three front-end stages are chained. The engine, the
  shell and the module loader all call it, so a change to the pipeline lands everywhere at once.
- `Engine` (`engine/CuffEngine.h`) parses and runs pieces of source against one interpreter and returns failures already
  rendered; it calls into the program, reads and sets its variables and lends it the host's functions. It owns the parsed
  programs, because the interpreter keeps pointers into them. `Engine::execute` is the one-call use, `Engine::parse` the
  parse-only one for tools.
- `EngineOptionsCli.h` reads the command-line flags that configure the engine. `cuffc` and `cuffsh` both call it, so
  the two accept the same flags.

## Front ends

A front end reads input, hands text to the engine, and prints what comes back. It does not parse code, run it or build
an error message. The rule is the point: when the engine changes a report, an option or a limit, the front ends follow
without being touched, and the shell's output stays identical to `cuffc`'s (a test compares them over every script in the
repository).

| Front end | Source | Notes |
| :--- | :--- | :--- |
| `cuffc` | `main.cpp` | Reads a file or standard input, runs it once through `Engine::execute`. |
| `cuffsh` | `cli/` | A long-lived `Engine` with its own line editor. See [shell architecture](shell-architecture.md). |
| WebAssembly | `wasm/bindings.cpp` | Exposes `execute` to JavaScript, and the formatter. |
| `cufffmt` | `formatter/` | The formatter. It reads source with the tokenizer's scanning functions and proves each result with the parser; it runs nothing. See [`cufffmt`](../reference/cufffmt.md). |

## Where state lives

- The interpreter holds the program's variables, the table of user functions with their compiled code, the table of classes, the machine's
  frames and registers, the tasks with their stacks, the records of the lists, maps and objects it made (for freeing cycles), the loaded modules and the module sources. An `Engine` keeps one interpreter for as long as it lasts. The class table belongs to the interpreter, not to the process, so two engines can declare different classes of the same name.
- Values are small tagged unions. Strings are shared and immutable; lists, maps and objects are shared and mutable, which is why
  assigning one to a second name shares it.
- Three pieces of state are process-wide, and all are locked: the table that turns identifier names into numbers
  (`NameInterner`), the random generator behind [`DLC:random`](../reference/dlc/random.md), which is one generator per
  process, so `random_seed` in one engine changes the sequence every other engine sees, and the table that numbers the engines'
  records of their values (`CycleHeap`). One `Engine` per thread therefore needs no further care. The rest is per engine, or
  per-thread bookkeeping: how much stack is left, and which engine is running on the thread.
- An `Engine` keeps every program it has run alive for as long as it lasts, because the interpreter holds pointers to the functions
  inside them, and compiled code points back into the syntax tree for the position of an error. A long-lived engine therefore grows with the amount of code it has run, until `reset()` starts it again.

## The object model

A class declaration is parsed into a `ClassDecl` (fields and methods) and registered with the interpreter before the program
runs, so classes, like functions, are known to the whole program. Registering builds a `ClassInfo` (`interpreter/ClassModel.h`):
the fields in layout order with the parent's first, and the methods with the inherited ones already merged in, so that a lookup
is one hash probe whatever the depth of inheritance. Names are the numbers from the `NameInterner`.

An object is a pointer to its class and a vector of field values, so it is shared the way a list is. Making one allocates it,
works out the default of every field from the oldest ancestor down, and runs the nearest `init`. A method call runs the method's
function with `self` bound to the object and with the class that *wrote* the method remembered, because `private` and `super`
start from that class and not from the class of the object. Inside a `with` block a name is looked up in the innermost object's
members before it is looked up outward.

The built-in `Error` class is written in the language itself and registered like any other class when an interpreter starts.
`fail` raises a `ProgramError` carrying the object, and the handlers of `or_else as` receive an `Error` object: the very
one that was raised for `fail`, and one built from the report for an error the engine raised.

Built-in values have methods through a table instead: `dlc/MethodTable.h` lists, for each method name, the library function that
runs with the value as its first argument. A user function or class method with the same name is looked up first.

## Related reading

- [How it works](how-it-works.md) for the rules a running program follows, and [Phenomena](../guide/phenomena.md) for what follows from them.
- [The bytecode machine](bytecode.md) for compiled code, the instruction set and how the machine runs it.
- [Source locations and error reports](source-locations.md) for how an error finds its line.
- [The error model](error-model.md) for what an error is and who may catch it.
- [Resource limits](resource-limits.md) for how the engine stays inside the stack and memory it has.
- [Design notes](design-notes.md) for the reasons behind the decisions in force, and their [archive](design-notes-archive.md).
