# Building

CuffScript is header-only C++17 with no third-party dependencies, so building is one compiler invocation. The `Makefile`
wraps it.

## Requirements

- A C++17 compiler: GCC, Clang (with libstdc++ or libc++, as on macOS), or MinGW-w64 on Windows. The code is built with
  `-Wall -Wextra -Werror` on all three, so a warning is a failure. Microsoft Visual C++ builds it too, with `/W4 /WX`; see
  [Building with MSVC](#building-with-msvc).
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
| `./cli/build.sh` | `cli/cuffsh`, the interactive shell (Linux, macOS), with the flags of `cuffc`, so that a program runs as fast in both. |
| `cli\build.bat` | `cli\cuffsh.exe` (Windows), statically linked as well. |
| `./formatter/build.sh` | `formatter/cufffmt`, the [formatter](../reference/cufffmt.md) (Linux, macOS). |
| `formatter\build.bat` | `formatter\cufffmt.exe` (Windows), statically linked as well. |
| `pyinstaller CuffScriptIDE.spec` (in `ide/`) | The IDE as a single file: `ide/dist/CuffScriptIDE.exe` on Windows, `ide/dist/CuffScriptIDE` elsewhere. `ide/requirements-build.txt` lists what it needs. |
| `iscc installer\cuffscript.iss` | The Windows installer, from the four Windows programs above; see [The Windows installer](#the-windows-installer). |

`make` rebuilds when any header under `engine/` changes; `make wasm` also when one under `formatter/` does, since the module
carries the formatter. The shell scripts do not use `-Werror`, so that a newer compiler's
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
the library reads (`--no-network` and `--allow-private-network`, `--no-filesystem`, `--allow-read` and `--allow-write`, `--hardware`) are unknown options and are not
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

Most libraries are a few per cent of `cuffc` or less; `hash`, `network`, `hardware` and `math` are the largest, and all of those that can be
left out make up about a third of it. `size cuffc`, on a build with a library and on one without it, says what that library costs with your compiler.

To test such a build, give the runner the same names: see [Testing](testing.md#a-reduced-build).

## The Windows installer

`installer/cuffscript.iss` is an [Inno Setup](https://jrsoftware.org/isinfo.php) script for Inno Setup 6.3 or later, 7 included.
It packs the files that the four Windows builds leave in the checkout, so build those first:

```powershell
mingw32-make -f Makefile.win                       # cuffc.exe
cli\build.bat                                      # cli\cuffsh.exe
formatter\build.bat                                # formatter\cufffmt.exe
cd ide; pyinstaller CuffScriptIDE.spec; cd ..      # ide\dist\CuffScriptIDE.exe
iscc installer\cuffscript.iss                      # installer\dist\cuffscript-<version>-windows-x64-setup.exe
```

The version comes from `VERSION.txt` at the root of the repository, so the installer, the programs' `--version` and the changelog agree;
`iscc /DAppVersion=1.2.3 installer\cuffscript.iss` sets another one. A missing input stops the compiler with the name of the
file. The output folder, `installer/dist/`, is ignored by git.

| Part | What the installer does |
| :--- | :--- |
| Files | `cuffc.exe`, `cuffsh.exe`, `cufffmt.exe`, `CuffScriptIDE.exe`, the licence, an icon, and the numbered examples with `examples/lib/` and their README, all in one folder. The IDE finds `cuffc.exe` beside itself. |
| Install mode | For the current user by default, into `%LOCALAPPDATA%\Programs\CuffScript`, without administrator rights. The first page offers an install for all users into `Program Files` instead; `/CURRENTUSER` and `/ALLUSERS` choose on the command line. |
| `PATH` (task, on by default) | Adds the install folder to the user's `Path`, or to the system's for an install for all users, once. Uninstalling removes that entry and leaves the rest. A terminal opened afterwards sees it. |
| `.cuff` files (task, on by default) | Registers `CuffScript.Source`, which opens a file in the IDE, and makes it the default for `.cuff`. A default that the user already picked in Windows' "Open with" wins over it; the IDE is still listed there. |
| Shortcuts | The IDE, the shell (started in Documents), the examples folder, a link to the documentation site and the uninstaller in the Start menu, and the IDE on the desktop if that task is chosen. |
| An installed CuffScript | Removed by its own uninstaller as a step of the setup, after **Install** is chosen and before any file is copied, whether it was installed for the current user or for all users: a file that the new version no longer has is not left behind, and the two modes do not end up side by side. The **Ready to Install** page lists what will be removed. When `cuffc`, `cuffsh`, `cufffmt` or the IDE is running from that folder, the setup asks for it to be closed (**Retry** or **Cancel**, which changes nothing); a silent setup stops instead, with exit code 7. Removing an install for all users asks for administrator rights; when the removal fails, the setup stops and says so. The old install's `PATH` entry and `.cuff` default are undone by its uninstaller and made again by the tasks of the new one. |
| A newer CuffScript | When the installed version is newer than the setup's, the setup asks before it starts whether to replace it, with **No** as the default, which closes the setup and changes nothing. A silent setup replaces it without asking. |
| Uninstalling | The uninstaller asks for the programs above to be closed when one is running from the install folder, in the same way; a silent uninstall stops instead, with exit code 1, and removes nothing. Removing an install for all users leaves its folder in `Program Files` behind, empty: Inno Setup's uninstaller does that, and the setup of a newer version, which runs without administrator rights for an install for the current user, cannot remove it either. |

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
into it, goes through `pathOfUtf8` and `utf8OfPath` (`engine/common/PathSandbox.h`). For macOS without a Mac, [`tests/macos/compile.py`](testing.md#macos-without-a-mac) compiles everything with Zig. For Windows without a Windows machine, a MinGW-w64 cross compiler
(`x86_64-w64-mingw32-g++`) catches errors in the `#ifdef _WIN32` code, and the result can be run under Wine.

Sanitizer builds are described in [Testing](testing.md#sanitizers).

## Building with MSVC

The makefiles and build scripts use MinGW-w64, and the release is built with it. A host program on Windows is more often built
with Visual C++, so the engine and the three programs compile with it as well, warnings as errors. From a **x64 Native Tools
Command Prompt** (or after `vcvars64.bat`), in the root of the repository:

```bat
cl /nologo /EHsc /W4 /WX /permissive- /utf-8 /std:c++17 /O2 /DNDEBUG /Fe:cuffc.exe main.cpp /link /STACK:8388608
cl /nologo /EHsc /W4 /WX /permissive- /utf-8 /std:c++17 /O2 /DNDEBUG /Fe:cli\cuffsh.exe cli\main.cpp /link /STACK:8388608
cl /nologo /EHsc /W4 /WX /permissive- /utf-8 /std:c++17 /O2 /DNDEBUG /I. /Fe:formatter\cufffmt.exe formatter\main.cpp /link /STACK:8388608
```

- `/utf-8`: the sources are UTF-8 without a byte-order mark, which MSVC otherwise reads in the ANSI code page.
- `/EHsc`: the engine reports errors with C++ exceptions.
- `/STACK`: the same reason as in `Makefile.win`. A host that runs scripts on a thread of its own gives that thread the stack
  instead; the engine measures what it has either way ([Resource limits](../internals/resource-limits.md)).
- The Windows library the engine needs (`ws2_32`) is named in the source with `#pragma comment`, so the command line lists none.

`<windows.h>` defines `TRUE`, `FALSE`, `IN`, `ERROR` and other short macros, so no name in the engine is spelt like one
(the keywords `in`, `true` and `false` are the tokens `KW_IN`, `KW_TRUE` and `KW_FALSE`). `tests\run.ps1` takes the build to
test from `CUFFC`, as on the other platforms: `$env:CUFFC='.\cuffc.exe'; .\tests\run.ps1`.

## Line endings

`.gitattributes` fixes the ones that matter: shell scripts, makefiles and test fixtures (`*.cuff`, `*.expected`, `*.expected_code`)
are checked out with LF on every platform, and `.bat` files with CRLF. Without it a Windows checkout would turn a bash script into
"bad interpreter: bash\r" and change the contents of a test program that contains a multi-line string. If a script fails with a
stray `\r` in its error message, the file was checked out without these rules.

## Platforms

| Platform | Toolchain verified | Notes |
| :--- | :--- | :--- |
| Linux | GCC, Clang | CI runs the suite on x86-64 and on ARM64 (AArch64); see [Continuous integration](ci.md#linux-arm64-build-and-test). |
| macOS | Apple Clang, libc++ | The Command Line Tools are enough. |
| Windows | MinGW-w64 (GCC), MSVC | Source is read as bytes, so CRLF files and non-ASCII paths behave the same as elsewhere. MSVC: see [Building with MSVC](#building-with-msvc). |
| WebAssembly | Emscripten | Has its own default stack budget; see [Resource limits](../internals/resource-limits.md). |
| Android | NDK r23 or newer (Clang, bionic) | `android/`: `cuffc` and `cuffsh` for arm64-v8a, armeabi-v7a, x86_64 and x86; see `android/README.md`. CI builds it on Linux. |
