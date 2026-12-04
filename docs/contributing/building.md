# Building

CuffScript is header-only C++17 with no third-party dependencies, so building is one compiler invocation. The `Makefile`
wraps it.

## Requirements

- A C++17 compiler: GCC, Clang (with libstdc++ or libc++, as on macOS), or MinGW-w64 on Windows. The code is built with
  `-Wall -Wextra -Werror` on all three, so a warning is a failure.
- `make` (`mingw32-make` on Windows).
- Optional: Python 3.8 or later for the documentation tool and the shell tests; the Emscripten SDK for the WebAssembly build.

## Targets

| Command | Builds |
| :--- | :--- |
| `make` | `cuffc`, the script runner, with `-O3 -flto -DNDEBUG`. |
| `make clean` | Removes it. |
| `make wasm` | The WebAssembly module, into `npm/dist/`. Needs Emscripten. |
| `make wasm-clean` | Removes the module. |
| `mingw32-make -f Makefile.win` | `cuffc.exe` on Windows. It links the Windows socket library, asks for a larger stack than the Windows default, because the parser and the compiler follow nested source recursively, and is linked statically, so there are no runtime DLLs to ship. |
| `./cli/build.sh` | `cli/cuffsh`, the interactive shell (Linux, macOS). |
| `cli\build.bat` | `cli\cuffsh.exe` (Windows), statically linked as well. |
| `pyinstaller CuffScriptIDE.spec` (in `ide/`) | The IDE as a single file: `ide/dist/CuffScriptIDE.exe` on Windows, `ide/dist/CuffScriptIDE` elsewhere. `ide/requirements-build.txt` lists what it needs. |
| `iscc installer\cuffscript.iss` | The Windows installer, from the three Windows programs above; see [The Windows installer](#the-windows-installer). |

`make` rebuilds when any header under `engine/` changes. The shell scripts do not use `-Werror`, so that a newer compiler's
new warnings cannot break a user's build; the checks below do.

## Build options

`EXTRA_CXXFLAGS` adds flags to every target, including `make wasm` and `Makefile.win`:

```sh
make EXTRA_CXXFLAGS=-DCUFF_DISABLE_NETWORK
```

| Flag | Effect |
| :--- | :--- |
| `-DCUFF_DISABLE_NETWORK` | Leaves out the socket client and its platform headers. `use DLC:network` still loads; its functions report that the feature is unavailable. The `tests/errors/libraries/network_*` cases test the client and are expected to fail in such a build. |
| `-DCUFF_EXCLUDE_DLC_<NAME>` | Leaves a library out; see below. `EXCLUDE_DLC` writes these for you. |

### Leaving libraries out

`EXCLUDE_DLC` names libraries that the binary should not have:

```sh
make -B EXCLUDE_DLC="network hardware"
```

A library left out is unknown to that binary, exactly as a name that never existed. `use DLC:network` is `E5-004`, and its hint
lists the libraries that are there; `x.sqrt()` without `DLC:math` is "number has no method 'sqrt'"; the command-line flags that only
the library reads (`--no-network` and `--allow-private-network`, `--no-filesystem`, `--hardware`) are unknown options and are not
in `--help`. Its code is not in the binary. `DLC:convert` cannot be left out: its functions are also built-ins of every program.
A name that is not one of the libraries that can be left out stops the build, with the list of those that can; that list is
`engine/dlc/libraries.txt`, the one every build reads. Use `make -B` after changing the list, because the binary does not depend on it.

The documentation, the IDE and `tools/docs.py` describe the full build: a library left out of one binary is still part of the
language. For C++, `Engine::Options` keeps every field in every build, so a host compiles against either; a field of a library
that is not there is not read.

| Build | How |
| :--- | :--- |
| `cuffc` | `make -B EXCLUDE_DLC="network hardware"` (also `make wasm`) |
| `cuffc.exe` | `mingw32-make -f Makefile.win -B EXCLUDE_DLC="network hardware"` |
| `cuffsh` | `EXCLUDE_DLC="network hardware" ./cli/build.sh`; on Windows `set EXCLUDE_DLC=network hardware` and then `cli\build.bat` |
| Android | `android/build.sh EXCLUDE_DLC="network hardware"`, or `-DCUFF_EXCLUDE_DLC="network;hardware"` for CMake |
| A host's own build | `-DCUFF_EXCLUDE_DLC_NETWORK -DCUFF_EXCLUDE_DLC_HARDWARE` on its compiler's command line |

What each library adds to `cuffc` on Linux, measured as the code and data that leaving it out takes away (GCC 13, `-O3 -flto`,
stripped; the file itself shrinks in whole 4 KB pages):

| Library | Code and data | Share of `cuffc` |
| :--- | ---: | ---: |
| `math` | 41.7 KB | 3.5% |
| `string` | 17.2 KB | 1.4% |
| `time` | 3.6 KB | 0.3% |
| `datetime` | 20.6 KB | 1.7% |
| `random` | 8.7 KB | 0.7% |
| `list` | 27.8 KB | 2.3% |
| `map` | 9.6 KB | 0.8% |
| `json` | 28.0 KB | 2.4% |
| `network` | 34.6 KB | 2.9% |
| `filesystem` | 37.1 KB | 3.1% |
| `csv` | 20.3 KB | 1.7% |
| `hash` | 44.2 KB | 3.7% |
| `path` | 15.4 KB | 1.3% |
| `hardware` | 35.1 KB | 2.9% |

Leaving all fourteen out takes 354 KB of code and data, 30% of the binary (868,896 bytes instead of 1,225,248). That is more than
the fourteen numbers add up to (344 KB), because a helper that two libraries share goes only when both do.

To test such a build, give the runner the same names: see [Testing](testing.md#a-reduced-build).

## The Windows installer

`installer/cuffscript.iss` is an [Inno Setup](https://jrsoftware.org/isinfo.php) script for Inno Setup 6.3 or later, 7 included.
It packs the files that the three Windows builds leave in the checkout, so build those first:

```powershell
mingw32-make -f Makefile.win                       # cuffc.exe
cli\build.bat                                      # cli\cuffsh.exe
cd ide; pyinstaller CuffScriptIDE.spec; cd ..      # ide\dist\CuffScriptIDE.exe
iscc installer\cuffscript.iss                      # installer\dist\cuffscript-<version>-windows-x64-setup.exe
```

The version comes from `kVersion` in `cli/Version.h`, so the installer, `cuffsh --version` and the changelog agree;
`iscc /DAppVersion=1.2.3 installer\cuffscript.iss` sets another one. A missing input stops the compiler with the name of the
file. The output folder, `installer/dist/`, is ignored by git.

| Part | What the installer does |
| :--- | :--- |
| Files | `cuffc.exe`, `cuffsh.exe`, `CuffScriptIDE.exe`, the licence, an icon, and the numbered examples with `examples/lib/` and their README, all in one folder. The IDE finds `cuffc.exe` beside itself. |
| Install mode | For the current user by default, into `%LOCALAPPDATA%\Programs\CuffScript`, without administrator rights. The first page offers an install for all users into `Program Files` instead; `/CURRENTUSER` and `/ALLUSERS` choose on the command line. |
| `PATH` (task, on by default) | Adds the install folder to the user's `Path`, or to the system's for an install for all users, once. Uninstalling removes that entry and leaves the rest. A terminal opened afterwards sees it. |
| `.cuff` files (task, on by default) | Registers `CuffScript.Source`, which opens a file in the IDE, and makes it the default for `.cuff`. A default that the user already picked in Windows' "Open with" wins over it; the IDE is still listed there. |
| Shortcuts | The IDE, the shell (started in Documents), the examples folder and the uninstaller in the Start menu, and the IDE on the desktop if that task is chosen. |
| Languages | English and Korean, chosen from the Windows display language. |

All of Inno Setup's command-line options work. An unattended install is, for example,
`cuffscript-<version>-windows-x64-setup.exe /VERYSILENT /CURRENTUSER /TASKS=addtopath,associate`, and `unins000.exe /VERYSILENT`
in the install folder removes it.

## Checking a build the way CI does

Before sending a change, build with the same strictness on the compilers you have:

```sh
g++     -std=c++17 -Wall -Wextra -Werror -O2 -o /tmp/cuffc main.cpp
clang++ -std=c++17 -Wall -Wextra -Werror -O2 -o /tmp/cuffc main.cpp
clang++ -std=c++17 -stdlib=libc++ -Wall -Wextra -Werror -fsyntax-only main.cpp   # the macOS standard library
g++     -std=c++20 -Wall -Wextra -Werror -fsyntax-only main.cpp                    # a host built as C++20
clang++ -std=c++23 -Wall -Wextra -Werror -fsyntax-only main.cpp                    # or as C++23
```

Header-only code that compiles with libstdc++ can still miss an `#include` that libc++ needs, which is the usual way a build
that passes on Linux fails on macOS. The engine is written in C++17, and a host that includes it may be built as C++20 or C++23,
where `std::filesystem::u8path` is deprecated and `path::u8string()` is a `std::u8string`: a path made from UTF-8 text, or turned
into it, goes through `pathOfUtf8` and `utf8OfPath` (`engine/common/PathSandbox.h`). For Windows without a Windows machine, a MinGW-w64 cross compiler
(`x86_64-w64-mingw32-g++`) catches errors in the `#ifdef _WIN32` code, and the result can be run under Wine.

Sanitizer builds are described in [Testing](testing.md#sanitizers).

## Line endings

`.gitattributes` fixes the ones that matter: shell scripts, makefiles and test fixtures (`*.cuff`, `*.expected`, `*.expected_code`)
are checked out with LF on every platform, and `.bat` files with CRLF. Without it a Windows checkout would turn a bash script into
"bad interpreter: bash\r" and change the contents of a test program that contains a multi-line string. If a script fails with a
stray `\r` in its error message, the file was checked out without these rules.

## Platforms

| Platform | Toolchain verified | Notes |
| :--- | :--- | :--- |
| Linux | GCC, Clang | |
| macOS | Apple Clang, libc++ | The Command Line Tools are enough. |
| Windows | MinGW-w64 (GCC) | Source is read as bytes, so CRLF files and non-ASCII paths behave the same as elsewhere. |
| WebAssembly | Emscripten | Has its own default stack budget; see [Resource limits](../internals/resource-limits.md). |
| Android | NDK r23 or newer (Clang, bionic) | `android/`: `cuffc` and `cuffsh` for arm64-v8a, armeabi-v7a, x86_64 and x86; see `android/README.md`. CI builds it on Linux. |
