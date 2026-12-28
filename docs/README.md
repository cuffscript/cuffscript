# CuffScript documentation

The documentation is organised by what you are trying to do. If you are new, start with
[Getting started](guide/getting-started.md).

## Guide: learn and do

| Page | Covers |
| :--- | :--- |
| [Installation](guide/installation.md) | The Windows installer, and building `cuffc`, `cuffsh` and `cufffmt` on Linux, macOS and Windows |
| [Getting started](guide/getting-started.md) | Running a script, your first program, the shell |
| [The IDE](guide/ide.md) | The desktop editor: tabs, the explorer, search, problems as you type, running a program |
| [A tour of the language](guide/language-tour.md) | Every part of the language, with examples that run |
| [Classes and objects](guide/classes-and-objects.md) | Your own kinds of thing: fields, methods, inheritance, `with`, error objects |
| [Phenomena](guide/phenomena.md) | Behaviour that follows from how the engine works, such as functions being known before the first line: each with a program that shows it |
| [Cookbook](guide/cookbook.md) | Short recipes for common jobs |
| [Text and patterns](guide/text-and-patterns.md) | Finding and changing text by shape |
| [Errors and debugging](guide/errors-and-debugging.md) | Reading an error report, `or_else`, the common errors, finding a bug |
| [Modules](guide/modules.md) | Splitting a program into files, and the sandbox |
| [Embedding the engine](guide/embedding.md) | Using CuffScript from a C++ program, and in the browser |
| [Running untrusted scripts](guide/untrusted-scripts.md) | What to switch off and what to limit for scripts you did not write |
| [FAQ](guide/faq.md) | The questions beginners ask first |

## Reference: look it up

| Page | Covers |
| :--- | :--- |
| [Language reference](reference/language.md) | The language, defined |
| [Classes and objects](reference/classes.md) | Classes, objects, inheritance, `with` and error objects, defined |
| [Grammar](reference/grammar.md) | What the parser accepts: statements, expressions, tokens and patterns |
| [Pattern syntax](reference/patterns.md) | The pattern language |
| [Libraries](reference/dlc/README.md) | One page per `use DLC:...` library |
| [Built-in functions](reference/builtins.md), [function index](reference/functions.md) | What is always available, and every function in one list |
| [`cuffc`](reference/cuffc.md), [`cuffsh`](reference/cuffsh.md) | The script runner and the interactive shell |
| [`cufffmt`](reference/cufffmt.md) | The formatter: its options, its style rules and how each result is checked |
| [C++ API](reference/cpp-api.md) | `Engine`, host functions, options and error reports |
| [The check before a run](reference/check.md) | Which mistakes are reported before a program starts, and how to switch that off |
| [Error catalogue](reference/errors.md) | Every error code, with an example and a fix |
| [Limits](reference/limits.md) | Every limit and the error it raises |
| [Known limitations](reference/known-limitations.md) | What the language does not do, and what surprises people |
| [Glossary](reference/glossary.md) | The words these pages use |

## Internals: how it works

| Page | Covers |
| :--- | :--- |
| [Architecture](internals/architecture.md) | The pipeline, the folders and the front ends |
| [How it works](internals/how-it-works.md) | What the engine does while a program runs: collecting, scopes, calls, sharing, memory, loops, errors, tasks |
| [The bytecode machine](internals/bytecode.md) | Compiled code: registers and frames, the instruction set, how names are settled, calls, loops, `or_else`, and the rules for changing the machine |
| [Source map](internals/source-map.md) | Which file does what |
| [Source locations and error reports](internals/source-locations.md) | How an error finds its line |
| [The error model](internals/error-model.md) | What an error is, and who catches it |
| [Resource limits](internals/resource-limits.md) | Stack, recursion and memory safety |
| [The shell's architecture](internals/shell-architecture.md) | How `cuffsh` is built |
| [Design notes](internals/design-notes.md) | Why the language and the engine are the way they are, with an [archive](internals/design-notes-archive.md) of how each decision was made |

## Contributing

| Page | Covers |
| :--- | :--- |
| [Contributing](../CONTRIBUTING.md) | Reporting bugs, proposing features, pull requests |
| [Building](contributing/building.md) | Targets, options, compilers, platforms |
| [Testing](contributing/testing.md) | The suites, adding a test, sanitizers |
| [Continuous integration](contributing/ci.md) | What each workflow checks and how to reproduce it |
| [Extending the engine](contributing/extending.md) | Adding a function, a statement, an error, a token |
| [Documentation](contributing/documentation.md) | How these pages are kept true |
| [Code style](contributing/code-style.md) | Conventions |
| [Releasing](contributing/releasing.md) | Versioning, the changelog and publishing |

## The project

[Changelog](CHANGELOG.md) · [Security policy](../SECURITY.md) · [Getting help](../SUPPORT.md) · [Code of conduct](../CODE_OF_CONDUCT.md) · [License](../LICENSE) · [Runnable examples](../examples/README.md)
