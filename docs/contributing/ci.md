# Continuous integration

Nine GitHub Actions workflows live in `.github/workflows/`, beside a tenth file, `ignore-check.yaml`, that seven of them call. Seven of them check a change before it is merged, one starts jobs again that GitHub had no machine for, and one writes the changelog after a release. Each program has its own: Build and Test and Sanitizers for the engine and `cuffc`, REPL Build and Test for `cuffsh`, Formatter Build and Test for `cufffmt`, and IDE Build for the IDE; Linux ARM64 Build and Test builds the three command-line programs on another processor; Documentation Check builds the three command-line programs, whose help the documentation embeds. This page says what each one does and
how to reproduce a failure on your own machine.

| Workflow | File | Runs on | What it checks |
| :--- | :--- | :--- | :--- |
| Build and Test | `build-and-test.yaml` | Every pull request, and every push to `main` that changes more than `docs/CHANGELOG.md`, `.workflowignore`, `formatter/`, `ide/` and the other programs' workflows | Builds `cuffc` and runs the engine and language suite on Linux and macOS; builds with MinGW-w64 and runs it on Windows; builds without the libraries that can be left out; builds for Android |
| Linux ARM64 Build and Test | `arm64-test.yaml` | Changes under `engine/`, `cli/`, `formatter/`, `tests/`, `examples/`, `main.cpp`, `Makefile` | Builds `cuffc`, `cuffsh` and `cufffmt` on Linux on ARM64 (AArch64), and runs the engine, shell and formatter suites |
| Formatter Build and Test | `formatter-test.yaml` | Changes under `formatter/`, `engine/`, `examples/` and `tests/` | Builds `cufffmt` and runs the formatter suite on Linux, macOS and Windows, under the sanitizers, and compiles it as C++17, C++20 and C++23 |
| REPL Build and Test | `repl-test.yaml` | Changes under `cli/`, `engine/`, `main.cpp`, `Makefile`, `Makefile.win` | Builds `cuffsh` and runs the shell suites, and builds it without some libraries |
| IDE Build | `ide-build.yaml` | Changes under `ide/`, `assets/` and `VERSION.txt` | Compiles its sources, runs the IDE test and builds the IDE with PyInstaller on Linux and Windows |
| Documentation Check | `docs-check.yaml` | Every pull request and every push to `main` | `python3 tools/docs.py check --require-binaries` |
| Sanitizers | `sanitizers.yaml` | Changes under `engine/`, `tests/`, `examples/`, `main.cpp`, `Makefile` | The engine suite, the comparisons with other implementations and the [texts that follow the code](testing.md#texts-that-follow-the-code) under AddressSanitizer and UndefinedBehaviorSanitizer, and the suite on the two other forms of the bytecode machine |
| Retry Unassigned Jobs | `retry-unassigned.yaml` | A run of one of the workflows above that failed, and a schedule | Nothing: it starts the jobs that never got a machine again |
| Update CHANGELOG on Release | `update-changelog.yaml` | A GitHub release being published | Opens a pull request that adds the release notes to the changelog |

All of them take their permissions from the workflow file: the checks only read the repository, the retry may start runs and checks nothing out, and the changelog workflow may write to a branch and open a pull request.

## Build and Test

- **Linux and macOS** (`ubuntu-latest`, `macos-latest`, not stopped by each other's failure): `make`, then `bash tests/run.sh`, the [sandbox on random paths](testing.md#the-sandbox-on-random-paths), the [patterns](testing.md#patterns-against-python) and the [libraries](testing.md#the-libraries-against-python) against Python, the [check before a run against runs](testing.md#the-check-against-runs), [programs against a second interpreter](testing.md#programs-against-a-second-interpreter), and [very deep nesting](testing.md#very-deep-nesting). macOS first installs GNU coreutils with Homebrew, because the test runner uses `timeout`, which a stock macOS does not have.
- **Windows** (`windows-latest`): installs MSYS2 with the MinGW-w64 toolchain, puts it on `PATH`, builds with `mingw32-make -f Makefile.win`, runs `tests/run.ps1`, the sandbox on random paths, the patterns and the libraries against Python, the check against runs, programs against a second interpreter, and very deep nesting. It then finds Visual Studio with `vswhere`, compiles `main.cpp` as C++20 and the embedding example as C++17 with MSVC (`/W4 /WX /permissive-`), builds `cuffc` with it and runs `tests/run.ps1` on that build ([Building with MSVC](building.md#building-with-msvc)).
- **Later C++ standards** (Linux): `cuffc` and the embedding example compiled as C++20 and as C++23 with GCC and Clang, warnings as errors, since a host that includes the engine may use either.
- **Reduced builds**: on Linux, `cuffc` without every library that can be left out, with the suite run on it in its `EXCLUDED_DLC` mode (see [Testing](testing.md#a-reduced-build)); on Windows, `cuffc.exe` without `network` and `hardware`, checked to have dropped `--hardware` from its help.
- **Android** (`ubuntu-latest`): `android/build.sh` with the NDK that the runner has, for the four ABIs, and once more for arm64-v8a without `network` and `hardware`. A runner with no NDK (a local `act` image) skips the job with a note.

A push to `main` that changes nothing but `docs/CHANGELOG.md` and `.workflowignore`, as merging the changelog pull request after a release does, does not start the workflow: neither file can change a build or a test. Nor does one that changes only `formatter/`, `ide/` or the workflows of those programs, of the shell and of Linux on ARM64, which nothing here uses; `cli/` does start it, because the Android build makes `cuffsh`. Other documents do start it, because `tests/coverage.py` reads some of them. A pull request always starts it, whatever it changes, because the rules of `main` require its jobs and a pull request would wait forever for a job that never starts.

A job that failed with no steps never ran: see [Retry Unassigned Jobs](#retry-unassigned-jobs).

To reproduce locally: `make && bash tests/run.sh` (Windows: `mingw32-make -f Makefile.win` and `powershell -File tests\run.ps1`). [Testing](testing.md) lists every section of the suite.

## Linux ARM64 Build and Test

Two jobs run side by side on `ubuntu-24.04-arm`, a machine with a 64-bit ARM processor (AArch64). `linux-arm64` builds `cuffc`
and `cufffmt` with GCC, then runs `bash tests/run.sh`, the [sandbox on random paths](testing.md#the-sandbox-on-random-paths), the
[patterns](testing.md#patterns-against-python) and the [libraries](testing.md#the-libraries-against-python) against Python, the
[check against runs](testing.md#the-check-against-runs), [programs against a second interpreter](testing.md#programs-against-a-second-interpreter), [very deep nesting](testing.md#very-deep-nesting) and [the formatter suite](testing.md#the-formatter-suite). `linux-arm64-shell`
builds `cuffc` and `cuffsh` and runs `cli/tests/run_tests.sh`, as [REPL Build and Test](#repl-build-and-test) does.

The commands are those of an x86-64 machine, so a failure here alone points at something that depends on the processor. The usual
ones are `char`, which is unsigned on Linux on ARM64, and the last digit of a decimal number, because GCC fuses a multiplication
and an addition into one instruction there. Without such a machine, a static build runs
[under QEMU](testing.md#android-without-a-device).

## Formatter Build and Test

The formatter has its own workflow, as the shell does. Its suite reads every program under `examples/` and `tests/`, and
`cufffmt` is built from the engine's headers, so a change to any of these starts it.

- **Linux and macOS**: `formatter/build.sh`, then [the formatter suite](testing.md#the-formatter-suite). On Linux,
  `formatter/main.cpp` is also compiled as C++17, C++20 and C++23 with GCC and Clang, warnings as errors.
- **Sanitizers** (Linux): the suite on a `cufffmt` built with AddressSanitizer and UndefinedBehaviorSanitizer, leak detection
  on.
- **Windows**: `formatter\build.bat` with MinGW-w64, then the suite.

To reproduce locally: `bash formatter/build.sh && python3 formatter/tests/run.py formatter/cufffmt`.

## IDE Build

On Linux and Windows the workflow installs `ide/requirements-build.txt`, compiles the sources under `ide/`, runs
[the IDE test](testing.md#the-ide-test) (on Linux under `xvfb-run`, which gives it a display) and builds the single-file program with
`pyinstaller CuffScriptIDE.spec`, as a release does. What the IDE knows of the functions is checked against the engine and the reference by the
[documentation check](documentation.md#what-the-check-covers), which runs on every change. To reproduce locally:
`python ide/tests/run.py`, then `pyinstaller CuffScriptIDE.spec` in `ide/`.

## REPL Build and Test

The shell has its own suites, which need a pseudo-terminal, so they are split by platform:

- **Linux and macOS**: builds `cuffc` and `cuffsh`, prints the versions of Python, `pyte`, `wcwidth`, the compiler and `make`, then runs `cli/tests/run_tests.sh` (the interactive suites, the fuzzer and the comparison with `cuffc`).
- **Windows**: builds both programs and runs `cli/tests/run_tests.ps1 -Suite native`, the native checks (piped scripts, error text identical to `cuffc`'s, UTF-8 paths, the flags, the limits). The interactive suites assert Unix terminal behaviour and are not run there.
- **Reduced build** (Linux and Windows): `cuffsh` built without `network` and `hardware`, checked to have dropped `--hardware` from its help (and, on Linux, to have kept `--no-filesystem`).

A shell test that fails only on a CI runner is usually timing; see [When CI fails and it passes for you](testing.md#when-ci-fails-and-it-passes-for-you).

## Documentation Check

Builds `cuffc`, `cuffsh` and `cufffmt`, whose help text and examples the check needs, and runs `python3 tools/docs.py check --require-binaries`. To fix a failure, run
`python3 tools/docs.py generate` and then the check; [Documentation](documentation.md#what-the-check-covers) lists what it covers.

## Sanitizers

Three jobs run side by side.

`address-and-undefined` builds `cuffc` with AddressSanitizer and UndefinedBehaviorSanitizer and runs the whole engine suite, unit tests included, under them, with leak detection on, and the [patterns](testing.md#patterns-against-python) and the [libraries](testing.md#the-libraries-against-python) against Python, the [check against runs](testing.md#the-check-against-runs) and [programs against a second interpreter](testing.md#programs-against-a-second-interpreter) on that build.

`cycles-and-threads` runs the suite under the same sanitizers on a build that looks for cycles at nearly every step (`-DCUFF_CYCLE_STRESS`), and the tasks test under ThreadSanitizer. The command to run it by hand is in [Testing](testing.md#sanitizers). The workflow only runs when something it could affect changed.

`other-routes` builds `cuffc` twice more: with `-DCUFF_DYNAMIC_NAMES`, which looks every name up at run time, and with `-DCUFF_VM_SWITCH`, `-DCUFF_FAR_GLOBALS` and `-DCUFF_VM_CHECK`, which jumps between instructions through a `switch`, reaches the program's variables by their address and checks what the machine and the [check before a run](../internals/check.md#keeping-it-honest) take for granted. It runs the whole suite on each, then runs random programs
through all three builds with `tests/fuzz.py` and fails if any two disagree; the programs that differed are kept as an artifact of the run. [Testing](testing.md#the-machines-other-routes) says what the two builds are for.

## Retry Unassigned Jobs

A job that ends with "The job was not acquired by Runner" and has no steps never ran: GitHub had no machine for it, which happens
mostly to macOS. It says nothing about the change, but it fails its run. When every failed job of a run is of that kind, this
workflow waits ten minutes and starts them again, unless somebody has done so by hand, up to four times; a run in which any job really failed is left as it is. After
the fourth time the run stays failed, with a warning in this workflow's log: use **Re-run failed jobs** later. GitHub takes the
workflow from `main` whatever branch the failed run was on, so a change to it works only once it is merged.

GitHub does not report the end of a run that its own bot started, as on the pull request that a
[release](#update-changelog-on-release) opens. The workflow is therefore also scheduled for twice an hour: it looks for failed runs of that kind from the last twelve hours, on
pull requests that are still open, and applies the same rule to them. GitHub starts scheduled runs late and leaves many of them
out, so hours can pass before it does; **Re-run failed jobs** on the page of the failed run starts the jobs at once.

## What `main` requires

The rules of the `main` branch let a pull request in when:

- `docs-check`, `build-and-test (ubuntu-latest)`, `build-and-test (macos-latest)`, `build-and-test-windows` and `build-android` have
  passed. A rule names a job as the list of checks shows it, so renaming one of these jobs, or listing `build-and-test.yaml` in
  `.workflowignore`, leaves every pull request waiting for a check that never comes. So does requiring a job of the Linux ARM64, Formatter,
  REPL, IDE or Sanitizers workflow: a rule does not start a job, and those start only for the files they are about.
- Somebody with write access other than its author has approved it. A maintainer who works alone has to bypass this rule for
  their own pull requests.

**Leave "Require code scanning results" off.** CodeQL's default setup does not analyse a pull request
[from a fork](https://docs.github.com/en/code-security/concepts/code-scanning/setup-types), so with that rule such a pull
request waits for a result that never comes, with every check in its list green, and can only be merged by bypassing the rules.
Without it CodeQL still analyses `main` and the pull requests from the repository's own branches.

Merge with **Squash and merge**, which makes one commit of a pull request. **Rebase and merge** puts each of its commits on `main`.

## Update CHANGELOG on Release

When a release is published, the workflow takes the release's tag, date, title and body, puts them at the top of `docs/CHANGELOG.md` under `## <tag> - <date>`, and opens a pull request for it. A second commit in it empties `.workflowignore` (to its comment line), when the release had listed a workflow there. The values from the release event reach the
script as environment variables, never as part of the script text, because a tag name can contain characters that a shell would act on. See [Releasing](releasing.md).

## Skipping a workflow for one commit

The seven workflows that check a change first call `ignore-check.yaml`, which reads `.workflowignore` as it
is in the commit being checked. The file lists workflow files, one per line (`docs-check.yaml`; a `*` matches any characters, and a
line that starts with `#` is a comment), and a workflow whose file is listed skips its jobs. It is for a commit that is known to fail a
check for a reason that the next commit removes, as a release does: see [Releasing](releasing.md#before-you-tag). Leave the file with
nothing but its comment line otherwise.

## Making a failure reproducible

1. Open the first failing step, not the last: later steps often fail because of the first.
2. Compare the tool versions the job printed with yours. The compiler, `make`, Python and the `pyte` version are the usual differences.
3. Run the same command from the repository root on a clean checkout, after `make clean` where a stale binary could matter.
4. For a platform you do not have, say so in the pull request rather than guessing: another contributor, or the next CI run, can usually reproduce it.
