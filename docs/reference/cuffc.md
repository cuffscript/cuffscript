# `cuffc`: the script runner

`cuffc` runs a CuffScript program from a file or from standard input. Build it with `make` (see [Building](../contributing/building.md)).

```text
cuffc [options] [script.cuff [arguments...]]
```

```sh
cuffc hello.cuff                      # run a file
echo 'print(1 + 1)' | cuffc           # read the script from standard input
cuffc --max-steps 1000000 --timeout 2000 job.cuff
cuffc --no-network --no-filesystem untrusted.cuff
cuffc --check hello.cuff              # look for mistakes, without running it
cuffc --ast hello.cuff                # show how the program was understood, without running it
cuffc --bytecode hello.cuff           # run it, showing the bytecode each part is compiled to
cuffc rename.cuff photos --dry-run    # args() gives the script ["photos", "--dry-run"]
```

With no file, or with `-`, the script is read from standard input. After `--`, every argument is a file name, so a file called `--odd.cuff` can be run with
`cuffc -- --odd.cuff`. Every argument after the script belongs to the script, even one that looks like an option: the script reads
them with [`args()`](builtins.md#arguments-exit-and-assert). The options of `cuffc` itself come before the script.

## Options

<!-- BEGIN GENERATED: help-cuffc -->
```text
Usage: cuffc [options] [script.cuff [arguments...]]
  (no file, or -)        read the script from stdin
  arguments...           given to the script as args(): every word after the script,
                         even one that starts with -
  --ast                  print tokens + AST instead of running the script
  --check                look the script through as before a run, and do not run it
  --bytecode             run the script, printing each piece of bytecode as it is compiled
  -h, --help             show this help and exit
  --version              show the version and exit
  --root <dir>           let 'use ... from' and DLC:filesystem reach anywhere under <dir>
  --max-steps <n>        stop after <n> loop iterations + function calls (0 = unlimited)
  --timeout <ms>         stop after <ms> milliseconds of run time (0 = unlimited)
  --no-check             run without looking for mistakes first
  --no-network           switch DLC:network off (calls into it raise E5-005)
  --allow-private-network
                         let DLC:network reach addresses that are not public (loopback, LAN, ...)
  --no-filesystem        switch DLC:filesystem off (calls into it raise E5-005)
  --allow-read <path>    let DLC:filesystem read this folder or file too, by its absolute path
  --allow-write <path>   the same, and also create, change and delete there
                         (each may be given more than once)
  --hardware             give DLC:hardware this computer's battery, temperature and beep
                         (off by default: every hw_ function then raises E4-044)
By default modules may be loaded from the script's own directory only.
```
<!-- END GENERATED: help-cuffc -->

| Option | What it does |
| :--- | :--- |
| `--ast` | Prints what the program was made of and does not run it: the raw tokens, the tokens after the lexer, the syntax tree, then `PARSE SUCCESS`. A program with a syntax error prints the error instead and exits with status 1. `--tokens` and `--debug` are older spellings of the same option. |
| `--check` | Looks the script through as [before a run](check.md) and does not run it: nothing is printed when all is well, and every mistake is reported otherwise. Modules are not loaded. |
| `--bytecode` | Runs the script and prints each piece of bytecode at the moment the engine compiles it: a top-level statement just before it runs, a function when it is first called, the default value of a field when the first object of its class is made. The listing goes to standard output, in order with what the program prints. [The bytecode machine](../internals/bytecode.md) explains how to read it. |
| `--root <dir>` | The folder that `use ... from` and [`DLC:filesystem`](dlc/filesystem.md) may reach. Without it they are confined to the folder of the script. See [Modules](../guide/modules.md). |
| `--max-steps <n>` | Stops the program with `E6-001` when the number of loop iterations plus calls of the program's own functions reaches `n`. Calls of library functions, `print` included, are not counted. `0` means unlimited, which is also the default. |
| `--timeout <ms>` | Stops the program with `E6-002` when it has been running for `<ms>` milliseconds of real time, measured with a steady clock that the system clock cannot move. `0` means unlimited, which is also the default. |
| `--no-check` | Runs the script without [the check](check.md) that comes first. |
| `--no-network` | Switches [`DLC:network`](dlc/network.md) off: every call into it raises `E5-005`. |
| `--allow-private-network` | Lets `DLC:network` reach the addresses that are not on the public internet, which it refuses by default: loopback, private and link-local addresses and the other ranges that [its reference](dlc/network.md#errors) lists. |
| `--no-filesystem` | Switches [`DLC:filesystem`](dlc/filesystem.md) off in the same way. |
| `--allow-read <path>`, `--allow-write <path>` | Let `DLC:filesystem` reach a folder or a file outside the script's own, to read it or to change it as well. See [files outside the folder](dlc/filesystem.md#files-outside-the-folder). |
| `--hardware` | Gives [`DLC:hardware`](dlc/hardware.md) what this computer has without a library: the battery, the temperature and a beep, as [its page](dlc/hardware.md#what---hardware-gives) lists. Without it every `hw_` function raises `E4-044`. |
| `-h`, `--help` | Prints the usage text and exits with status 0. |

A number given to `--max-steps` or `--timeout` must be a non-negative decimal integer: a sign, a space, trailing text or a value that is too large is a command-line error.

An option that `cuffc` does not know is an error (exit status 2), and so is an option that needs a value and has none,
or a malformed value. The engine options (`--root`, `--max-steps`, `--timeout`, `--no-check`, `--no-network`, `--allow-private-network`, `--no-filesystem`, `--allow-read`, `--allow-write`, `--hardware`) are shared with
[`cuffsh`](cuffsh.md): both programs read them with the same code, so they mean the same thing in both, and a host that embeds the engine can read them with
`parseEngineOption` ([C++ API](cpp-api.md#command-line-options)).

A host that runs scripts it did not write should always give `--max-steps` and `--timeout`, because the engine has no budget unless one is set.
[Running untrusted scripts](../guide/untrusted-scripts.md) explains the rest.

## Output streams

What the script prints with `print` goes to standard output. Everything `cuffc` itself reports goes to standard error, so `cuffc script.cuff > out.txt` keeps the report on the screen. (On Windows, output that goes to a file is written there in larger pieces, at least every tenth of a second while the script prints; a console or another program gets it as it comes.)

```text
$ cuffc fail.cuff > out.txt
ERROR: [E4-006] Runtime Error at line 2, column 9
  |
2 | print(1 / 0)
  |         ^ division by zero
```

Output that the script produced before the error has already been written. `input` reads standard input, so a script that reads input cannot also be read from standard input;
give it as a file.

## Exit status

| Status | Meaning |
| ---: | :--- |
| 0 | The script ran to the end (or `--help` was asked for, or `--ast` parsed the program, or `--check` found nothing). |
| 1 | The script failed with an error (any error code, including a budget running out), `--check` found a mistake, the file could not be read, or the output could not be written (a full disk). |
| 2 | The command line was wrong. |
| any | The script called [`exit(status)`](builtins.md#arguments-exit-and-assert): `cuffc` ends with that status, from 0 to 255, and prints nothing of its own. |

An error is printed to the standard error stream, starting with `ERROR: `, in the form described in
[reading an error report](../guide/errors-and-debugging.md#reading-an-error-report). A file that cannot be opened is reported as `Error: Cannot open file '<name>'` and also exits with status 1.

When the script has ended, `cuffc` writes out what is left of its output and exits without taking the program's values apart one
by one: the operating system takes the memory back at once. A host that embeds the engine destroys its `Engine` as usual
([memory](cpp-api.md#memory)).

## Where modules are looked up

`use name from ./dir` is resolved against the directory of the script, and may not leave it. With
`--root <dir>` it may reach anywhere under `<dir>` instead. A script read from standard input counts as being in
the current directory. See [Modules](../guide/modules.md).

## Reading a program that is not UTF-8

Source is UTF-8. A leading byte order mark is ignored, and lines may end in LF or CRLF. The file is read as
bytes, so it is not changed on the way in on any platform. The engine does not check the text inside a string literal for valid UTF-8, so a stray byte there is passed through to the output as it is; a
program in another encoding (Latin-1, EUC-KR, Shift-JIS) should be converted to UTF-8 first.

## Text and file names on Windows

`cuffc.exe` reads its command line as Unicode, so a script's name and folder may hold any character, whatever language Windows is
set to, and a module beside the script is found by the same folder. On a console, what the program prints and what `input()` reads
are UTF-8 for as long as it runs, whatever the console's own code page is (949 for Korean, 437 for English), so `print("한글")`
is not garbled; the console's code page is put back when the program ends, also after Ctrl+C. When the output goes to a pipe or a file, its bytes are the
program's UTF-8, unchanged, as on every other platform.
