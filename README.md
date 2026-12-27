<p align="center">
    <a href="https://cuffscript.pages.dev/">
        <img src="https://raw.githubusercontent.com/cuffscript/cuffscript/refs/heads/main/assets/cuffscript_horiz.svg" alt="CuffScript" width="360" />
    </a>
</p>

<h1 align="center">The CuffScript programming language</h1>

<p align="center">
    <img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat&logo=cplusplus&logoColor=white" alt="C++17" />
    <img src="https://img.shields.io/badge/License-Apache%202.0-red?style=flat" alt="Apache 2.0 license" />
    <a href="https://npmjs.com/package/cuffscript-wasm/"><img src="https://img.shields.io/badge/npm-WASM%20package-CB3837?style=flat&logo=npm&logoColor=white" alt="npm WASM package" /></a>
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/build-and-test.yaml/badge.svg" alt="Build and Test">
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/arm64-test.yaml/badge.svg" alt="Linux ARM64 Build and Test">
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/repl-test.yaml/badge.svg" alt="REPL Build and Test">
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/formatter-test.yaml/badge.svg" alt="Formatter Build and Test">
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/ide-build.yaml/badge.svg" alt="IDE Build">
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/sanitizers.yaml/badge.svg" alt="Sanitizers">
    <img src="https://github.com/cuffscript/cuffscript/actions/workflows/docs-check.yaml/badge.svg" alt="Documentation Check">
</p>

CuffScript is a lightweight scripting language designed for readable, natural-language-like syntax and simple general-purpose scripting. This repository brings together the language's core source code, documentation, command-line tools (including the REPL and the formatter), an IDE, example programs, test files, logo assets, and other supporting resources.

The engine can be used through the command-line interpreter, embedded in a C++ application, or run in a browser through WebAssembly.

```cuff
str name = "World"

func greet(str person) do:
    return f"Hello, {person}!"
end

print(greet(name))
```

```output
Hello, World!
```

## Quick Start

### Install Requirements

Before building CuffScript, make sure you have:

- A C++17 compatible compiler (GCC, Clang, or MinGW-w64 on Windows)
- `make` available on your system (`mingw32-make` on Windows)

If you are using Linux or macOS, the standard system `make` should work. If you are on Windows, install MinGW-w64 and ensure it is on your `PATH` before running the build commands below. [Installation](docs/guide/installation.md) has the details for each platform.

### Build

On Linux or macOS:

```sh
make
```

On Windows with MinGW:

```powershell
mingw32-make -f Makefile.win
```

The executable is `cuffc` on Linux/macOS and `cuffc.exe` on Windows. The interactive shell is built separately with `./cli/build.sh` (`cli\build.bat` on Windows). [Building](docs/contributing/building.md) has every other target and option.

### Run a Script

```sh
./cuffc examples/01_hello.cuff
```

On Windows:

```powershell
.\cuffc.exe examples\01_hello.cuff
```

To read a script from standard input, run `cuffc` without a file. Use `--help` to see available command-line options.

## A Longer Example

```cuff
list scores = [72, 95, 88, 61]
number total = 0

loop each number score in scores do:
    if score >= 70 do:
        total = total + 1
    end
end

print(f"{total} of {length(scores)} passed")

str code = "AB-1234"
if code matches p"[up]2-[num]4" do:
    print("the code has the right shape")
end

class Player do:
    str name = "unknown"
    number points = 0

    func init(str name) do:
        self.name = name
    end

    func score(number n) do:
        self.points = self.points + n
    end
end

Player ann = Player("Ann")
ann.score(30)
print(f"{ann.name} has {ann.points} points")
```

```output
3 of 4 passed
the code has the right shape
Ann has 30 points
```

## What It Includes

- Variables, constants, functions, conditionals, and loops
- Lists, ordered maps, indexing, and slicing
- Classes with fields, methods, inheritance and private members, and a `with` block
- A built-in pattern-matching language with word-style tokens (`[num]`, `[email]`) instead of cryptic symbols, and patterns as values (`p"..."`)
- Async functions, modules, and recoverable errors that are objects (`or_else as`, `fail`)
- Sixteen built-in libraries: math (with bit operations), strings, lists, maps, conversion, time, dates, random numbers, JSON, CSV, hashes and encodings, binary formats, paths, files, a small HTTP client, and the device's hardware (battery, buttons, lights, sensors, pins), which the host program gives
- Error reports with the source line, a caret under the position, and a hint, and a [catalogue](docs/reference/errors.md) of every error code
- Limits on nesting, recursion, size and matching work, so a script can fail without crashing its host
- A C++ API for embedding the engine, plus WebAssembly and Android builds, and builds without the libraries a device does not need
- A [formatter](docs/reference/cufffmt.md) that proves each result against the engine's parser before writing it
- A desktop [IDE](docs/guide/ide.md), and a Windows installer that sets up `cuffc`, `cuffsh`, `cufffmt`, the IDE and the examples ([Installation](docs/guide/installation.md#the-windows-installer))

## Documentation

Everything is under [`docs/`](docs/README.md), organised by what you are trying to do:

| If you want to...                  | Read                                                                                                                                                                                                                                                                                    |
| :--------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Build it and run your first script | [Installation](docs/guide/installation.md), [Getting started](docs/guide/getting-started.md), [the IDE](docs/guide/ide.md)                                                                                                                                                              |
| Learn the language                 | [A tour of the language](docs/guide/language-tour.md), [classes and objects](docs/guide/classes-and-objects.md), [the cookbook](docs/guide/cookbook.md), [the FAQ](docs/guide/faq.md)                                                                                                   |
| Look something up                  | [Language reference](docs/reference/language.md), [classes](docs/reference/classes.md), [grammar](docs/reference/grammar.md), [libraries](docs/reference/dlc/README.md), [patterns](docs/reference/patterns.md), [errors](docs/reference/errors.md), [limits](docs/reference/limits.md) |
| Use the shell, the runner or the formatter | [`cuffsh`](docs/reference/cuffsh.md), [`cuffc`](docs/reference/cuffc.md), [`cufffmt`](docs/reference/cufffmt.md)                                                                                                                                                                         |
| Embed the engine in a C++ program  | [Embedding the engine](docs/guide/embedding.md), [C++ API](docs/reference/cpp-api.md), [running untrusted scripts](docs/guide/untrusted-scripts.md)                                                                                                                                                         |
| Understand how it works            | [Architecture](docs/internals/architecture.md), [source map](docs/internals/source-map.md)                                                                                                                                                                                              |
| Contribute                         | [Contributing](CONTRIBUTING.md)                                                                                                                                                                                                                                                         |

Runnable programs are in [`examples/`](examples/README.md), and the WebAssembly package is described in [`npm/README.md`](npm/README.md).

## Repository layout

| Path               | Contents                                                        |
| :----------------- | :-------------------------------------------------------------- |
| `engine/`          | The language engine (header-only C++17)                         |
| `main.cpp`, `cli/` | `cuffc`, the script runner, and `cuffsh`, the interactive shell |
| `formatter/`       | `cufffmt`, the formatter                                        |
| `wasm/`, `npm/`    | The WebAssembly binding and the npm package                     |
| `ide/`             | The desktop IDE                                                 |
| `installer/`       | The Windows installer (Inno Setup)                              |
| `android/`         | The Android build                                               |
| `examples/`        | Runnable programs, error cases and a C++ embedding example      |
| `tests/`           | The engine and language test suite                              |
| `tools/`           | The documentation generator and checker                         |
| `docs/`            | The documentation, including the [changelog](docs/CHANGELOG.md) |

## Getting help and contributing

Questions, bug reports and proposals are welcome: see [Getting help](SUPPORT.md) and [Contributing](CONTRIBUTING.md). Security problems are reported privately; see the [Security Policy](SECURITY.md). Everyone taking part is expected to follow the [Code of Conduct](CODE_OF_CONDUCT.md). The people who have helped are thanked in [Thanks](THANKS.md).

## Tests

```sh
bash run_all_tests.sh                  # Linux, macOS
powershell -File run_all_tests.ps1     # Windows
```

It builds everything and runs every suite; a suite whose Python packages are missing is skipped and says so. See [Testing](docs/contributing/testing.md).

## License

CuffScript is licensed under the [Apache License 2.0](LICENSE).
