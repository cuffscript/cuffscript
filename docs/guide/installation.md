# Installation

CuffScript is built from source: the engine is header-only C++17 with no third-party dependencies, so building is one compiler invocation. On Windows, an installer can be used instead. This page gets you from a fresh machine to a working `cuffc`, `cuffsh` and `cufffmt`.
[Building](../contributing/building.md) has every target and option, and the checks contributors run.

## The Windows installer

On Windows 10 or 11 (64-bit) there is a shorter way: a release's `cuffscript-<version>-windows-x64-setup.exe` installs `cuffc`,
`cuffsh`, the formatter `cufffmt`, the IDE and the examples, with nothing to build. It installs for your user account without
administrator rights, puts the three programs on your `PATH`, and opens `.cuff` files in the IDE; both can be switched off on the page that lists
them. Open a new terminal after installing, and `cuffc program.cuff` works from any folder. "CuffScript" in the Start menu has
the IDE, the shell, the examples and a link to the documentation, and Windows' "Installed apps" removes it. The setup of a
newer version removes the one that is installed first; close CuffScript before running it. Windows may warn about an installer it has not
seen before; **More info** and **Run anyway** continue. An installation for all users puts the examples under Program Files,
where a program cannot write; [two of them](../../examples/README.md) need a copy in a folder of your own. What else it does is in
[Building](../contributing/building.md#the-windows-installer).

The rest of this page builds from source, which every platform can do.

## What you need

| You need | For |
| :--- | :--- |
| A C++17 compiler: GCC, Clang, or MinGW-w64 on Windows ([MSVC](../contributing/building.md#building-with-msvc) builds it too) | Building everything |
| `make` (`mingw32-make` on Windows) | The `Makefile` |
| Python 3.8 or later (optional) | The documentation check and the shell tests |
| The Emscripten SDK (optional) | The WebAssembly build |

## Get the source

```sh
git clone https://github.com/cuffscript/cuffscript.git
cd cuffscript
```

A source archive of a release works as well; unpack it and change into the folder.

## Linux

Install a compiler and `make` with your package manager, for example:

```sh
sudo apt install build-essential        # Debian, Ubuntu
sudo dnf install gcc-c++ make           # Fedora
sudo pacman -S gcc make                 # Arch
```

Then build the script runner, the shell and the formatter:

```sh
make                  # cuffc, the script runner
./cli/build.sh        # cli/cuffsh, the interactive shell
./formatter/build.sh  # formatter/cufffmt, the formatter
```

The programs for Linux on the [releases page](https://github.com/cuffscript/cuffscript/releases) are built on a recent Ubuntu, and need the C library 2.38 and the C++ library of GCC 14 or later: Ubuntu 24.04, Debian 13 and Fedora 40 have them. On an older system they end with
a message such as `version 'GLIBC_2.38' not found`; build the programs there as above, which takes a minute or two and nothing but a compiler for C++17.
The IDE for Linux needs the C library 2.42, which Ubuntu 26.04 has. Anywhere else it runs [from its source](ide.md) with Python and Tk.

## macOS

The Command Line Tools provide Apple Clang and `make`:

```sh
xcode-select --install
make
./cli/build.sh
./formatter/build.sh
```

## Windows

Install [MSYS2](https://www.msys2.org), open the **MSYS2 UCRT64** shell, and install the toolchain:

```sh
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-make
```

Put `C:\msys64\ucrt64\bin` (or wherever MSYS2 is installed) on your `PATH`, then build from PowerShell or cmd:

```powershell
mingw32-make -f Makefile.win       # cuffc.exe
cli\build.bat                      # cli\cuffsh.exe
formatter\build.bat                # formatter\cufffmt.exe
```

The programs stand alone: there are no DLLs to ship with them. Run `cuffsh.exe` from cmd, PowerShell or Windows Terminal. Git Bash (mintty) gives
Windows programs no console, and `cuffsh` says so and exits; `winpty cuffsh.exe` works there.

## Check that it works

```sh
./cuffc examples/01_hello.cuff
echo 'print(6 * 7)' | ./cuffc
./cli/cuffsh --version
```

The first prints a greeting, the second prints `42`, and the third prints the version of the shell. To run the whole test suite, see [Testing](../contributing/testing.md).

## Put it on your path

Copy or link the binaries somewhere your shell looks:

```sh
sudo cp cuffc cli/cuffsh formatter/cufffmt /usr/local/bin/        # Linux, macOS
```

On Windows, copy `cuffc.exe`, `cli\cuffsh.exe` and `formatter\cufffmt.exe` into one folder and put it on `PATH`. After that, `cuffc program.cuff` works from any folder. A program does not need anything installed next to it: the engine, the libraries and the
standard functions are inside the binary.

## Smaller or different builds

A build can leave out libraries that a device has no use for, or the network client. [Building](../contributing/building.md#build-options) has the options, and there is an
[Android build](../../android/README.md).

## Building for the browser

```sh
make wasm        # needs the Emscripten SDK; writes npm/dist/
```

The result is the module that the `cuffscript-wasm` npm package ships. See [Embedding the engine](embedding.md#webassembly-and-npm).

## When the build fails

- **`error: ... -Werror`**: the project builds with `-Wall -Wextra -Werror`, so a compiler that is much newer than the ones tested may reject a warning. Build with `make EXTRA_CXXFLAGS=-Wno-error` to see whether it is only a warning, and report it as a bug.
- **`g++: command not found`** or **`make: command not found`**: install the tools above. On Windows, check that the MinGW folder is on `PATH` in the shell you are using.
- **A slow build**: `make` optimises the whole program at once (`-O3 -flto`), so it can take a while on a small machine. Nothing is wrong; it is one large compilation unit.
- **"bad interpreter: /usr/bin/env bash\r"** when running a script: the file was checked out with Windows line endings; see [line endings](../contributing/building.md#line-endings).

## Where to go next

- [Getting started](getting-started.md): your first program.
- [A tour of the language](language-tour.md).
- [`cuffc`](../reference/cuffc.md), [`cuffsh`](../reference/cuffsh.md) and [`cufffmt`](../reference/cufffmt.md), the three programs you just built, and [the IDE](ide.md).
