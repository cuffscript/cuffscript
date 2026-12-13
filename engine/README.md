# `engine/`

The CuffScript language engine: header-only C++17, no dependencies. Everything that defines the language is here; the programs that
use it (`main.cpp`, `cli/`, `wasm/`) are thin.

| Folder | Contents |
| :--- | :--- |
| `common/` | Shared vocabulary: tokens, locations, errors and codes, limits, UTF-8 and width helpers, the path sandbox |
| `lexer/`, `parser/` | Source text to syntax tree |
| `bytecode/` | The instruction set and compiled code, and the compiler from syntax tree to bytecode |
| `interpreter/` | The machine that runs bytecode, values, classes and objects, native function table, module loader |
| `regex/` | The pattern language |
| `dlc/` | The libraries behind `use DLC:...` |
| `net/` | The HTTP client for `DLC:network` |
| `debug/` | The printers behind `cuffc --ast` and `cuffc --bytecode` |

Entry points: `CuffEngine.h` holds `Engine`, which runs a whole program or one piece at a time and is the whole public API;
`parseProgram`, at the end of `parser/Parser.h`, is the one place the front-end stages are chained; and `EngineOptionsCli.h` reads the
command-line flags that configure the engine.

How it fits together is in [Architecture](../docs/internals/architecture.md), how compiled code runs is in [The bytecode machine](../docs/internals/bytecode.md), and which file does what is in the [Source map](../docs/internals/source-map.md); the public API is in the [C++ API reference](../docs/reference/cpp-api.md); how to add to it is in
[Extending the engine](../docs/contributing/extending.md); the conventions are in [Code style](../docs/contributing/code-style.md).
