## v9.0.2 - 2027-01-02

## Description

This version repairs one mistake. No program has to be changed.

- **Fixed: the range of a loop can end with a variable called `count`, `find`, `match`, `replace` or `split` when a step follows.** This was refused as a syntax error, with the advice to write `count(text, by)`:

    ```cuff
    number count = 3
    loop repeat number i = 1 ~ count by 1 do:
        print(i)
    end
    ```

    - These words had a syntax of their own in old versions, and `by` was taken for a part of it.
    - Who writes `step` instead of `by` behind such a variable is told about `by`, as everywhere else.
- **Checked:** the whole suite (777 tests on Windows, 779 on Linux), on Linux also under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`. 3,000 random programs against 9.0.1 and 4,000 against the second interpreter: no difference.

---

## v9.0.1 - 2027-01-02

## Description

This version repairs modules that fail while they are loaded, makes patterns faster and the programs smaller, and is stricter about answers from the network. No program that works with 9.0.0 has to be changed, apart from the two cases marked as a behavior change.

- **Fixed: a module with a class can be loaded again after it failed.** Trying again, or loading another module in its place, ended with "class 'Box' is already declared" (`E4-038`):

    ```cuff
    use shapes from ./lib or_else do:
        use shapes from ./spare
    end
    ```

    - The class that is declared next takes the name. Objects that were made of the earlier one keep it.
- **Fixed: a module that reads a module which failed and was loaded again** went on reading the variables of the first attempt. It reads those of the second.
- **Fixed: a function with an `or_else` behind it was unknown to the check before the run,** which then refused every call of it.
- **Behavior change: an `or_else` behind a class is an error (`E4-036`).** The class used to disappear without a word. A class is declared before the program runs, so there is nothing for the handler to protect.
- **New in the WebAssembly package: `cuffRun` and `cuffBytecode` take the program's own file,** as `cuffc` and `cuffsh` do:

    ```js
    mod.cuffRun(source, "/project", "/project/main.cuff");
    ```

    - A module that uses that file (`use main from .`) then reads the variables of the running program. Without the argument, which can be left out, the file is run again as a module, as before.
- **Network**
    - Behavior change: a response with two different `Content-Length` headers, or with a chunk longer than it says, is refused (`E4-028`).
    - A line of a response that has exactly the longest length allowed was read or refused depending on how it was cut into packets. It is read.
    - IPv6 addresses of the form `::ffff:0:a.b.c.d` are judged by the IPv4 address in them, so a private one is refused like any other.
    - Many requests that end one right after the other no longer use more of the stack each time.
- **Faster patterns**
    - LogSieve, which reads log files with long patterns, needs less than half the time. Most other patterns take 3% to 20% fewer instructions, and `[email]` takes 6% more.
    - Programs without patterns run as fast as in 9.0.0.
- **Smaller programs:** `cuffc` is 25 KB smaller on Windows and 20 KB on Linux, `cuffsh.exe` 25 KB.
- **For those who build it themselves:** `-O2` without link-time optimization gave a false warning about `free` with GCC 15, which stopped a build with `-Werror`.
- **Comments in the source code** were gone through: wrong and outdated ones corrected, needless ones removed, and reasons added where the code does not show them.
- **Tests**
    - New: `tests/coverage_fuzz.cpp` changes programs, patterns, data and responses at random, and keeps the changes that make other code run. It runs in the sanitizer workflow.
    - New: `wasm/tests/run.mjs` runs the programs of the suite in the WebAssembly module and calls each of its functions.
    - The second interpreter of `tests/reference_fuzz.py` knows modules that fail the first time and modules with classes.
- **Checked**
    - The whole suite (777 tests on Windows, 779 on Linux) on Windows and Linux with GCC, on Linux with Clang as C++20, with GCC as C++23 for processors with fused multiply-add, without optimization, under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`, looking for cycles at nearly every step, and on the machine's other routes. A build without any optional library. The thread and task tests under ThreadSanitizer.
    - All 445 programs of the suite with Visual C++ as C++17 and C++20 and on 32-bit Windows. Everything compiles for macOS, for ARM and with musl. The WebAssembly module with 438 programs. The shell, the formatter and the IDE with their own tests.
    - 27,000 random programs against the second interpreter, 13,000 between builds and against 9.0.0, 8,000 against the check, 162,000 random patterns against the matcher of 9.0.0, and 1.8 million texts changed at random under the sanitizers: no difference and no crash.
    - song and LogSieve run unchanged: the same songs byte for byte, and all 153 tests.

---

## v9.0.0 - 2027-01-02

## Description

In this version a module has the variables of its top level to itself. Its functions always find them, they cannot be changed from outside by accident, and the file that uses the module reads them by its name: `price.rate`. Programs that read a variable of a module have to be changed in those places; an error says how.

- **Changed: a module's variables stay in the module.** They used to be copied into the scope that wrote `use`.

    ```cuff
    use price from ./lib

    number rate = 3
    print(with_tax(1000), price.rate, rate)
    ```

    - `global` in a function of a module names a variable of that module, whoever calls the function. A module may call its own functions while it is being loaded, and `use` may stand in a function; both ended with "undefined variable" before.
    - A module no longer replaces a variable of the program that has the same name, and the program no longer changes one of the module.
    - Functions and classes are used as before, by their names alone: `with_tax(1000)`.
- **New: `module.name` reads a variable of a module,** anywhere in the file that has the `use`, in functions without `global`, and as the default of a field. It can only be read: assigning to it, `add` and `remove` are `E2-007`. A `pure` function cannot read it (`E4-027`).
- **New error `E2-011`:** in one function, or at the top level, a name is either a module that is read as `price.rate` or a variable. Give the variable another name. A parameter `price` in a function that reads nothing of the module is no mistake, and in a `with` block a member of the object still comes first.
- **Changed: a module can use the file of the program,** which is then not run a second time. `use main from .` lets a module read `main.score`.
- **What to change in a program**
    - `rate`, when it is a variable of the module `price`, becomes `price.rate`. The error for the old form names the module.
    - A program that assigned to a variable of a module calls a function of the module that does it.
    - A module that read a variable of the program with `global` takes it as an argument, or uses the file of the program.
    - Programs without modules, and those that only call functions and use classes of their modules, need no change.
- **For hosts**
    - `Engine::get` and `Engine::set` reach the variables of the program, and no longer those that a module declared.
    - New option `scriptFile`: the file that the program was read from, for modules that use it. `cuffc` and `cuffsh` set it.
- **Also in this version**
    - The check before a run knows more in programs with modules: a variable that nothing declares is reported by `cuffc --check` too, which loads no modules, and functions that load a module are checked like all others.
    - The IDE offers to change `rate` to `price.rate`.
    - Programs run as fast as in 8.1.0: between 1.5% fewer and 1.1% more instructions in fourteen programs, and a variable of a module is as fast as one of the program. A file with 300 `use` lines takes 3% more. `cuffc.exe` is 8 KB larger.
    - **Tests.** The second interpreter of `tests/reference_fuzz.py` knows modules, and half of its programs have one or two that load each other, in functions, in blocks and in circles, and fail now and then.
- **Checked**
    - The whole suite (775 tests on Windows, 777 on Linux) on Windows and Linux with GCC, on Linux with Clang as C++20, with GCC as C++23 for processors with fused multiply-add, without optimisation, under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`, looking for cycles at nearly every step, and on the machine's other routes. All 438 programs of the suite with Visual C++ as C++17 and C++20, on 32-bit Windows and on Linux with musl. Everything compiles for macOS. The WebAssembly module with 436 programs. The shell, the formatter and the IDE with their own tests.
    - 10,000 random programs against the second interpreter, half of them with modules: no difference. 1,500 between builds, 1,500 against 8.1.0 and 1,500 against the check: no difference. 300 damaged programs under the sanitizers: every one ends with a report.
    - Nine rules of the new code broken on purpose: the tests notice each. Each memory allocation refused in turn while modules are loaded: no crash, and the engine goes on.
    - song and LogSieve run unchanged: the same songs byte for byte, and all 153 tests.

---

## v8.1.0 - 2027-01-01

## Description

This version adds two statements that say in one line what took two: names in brackets, which take a list apart, and `+=`, `-=`, `*=` and `/=`. It also corrects an old mistake with lists that are added to their own items. No program for 8.0.0 has to be changed.

- **New: names in brackets declare a variable for each item of a list.** That is how a function gives back several values:

    ```cuff
    func list divide(number a, number b) do:
        return [(a - a % b) / b, a % b]
    end

    [number whole, number rest] = divide(17, 5)
    constant [str HOST, number PORT] = ["localhost", 8080]
    ```

    - Each name is a declaration as any other: it has a type, which is checked (`E4-020`), and the name must be new. `any` takes every value.
    - The list must have exactly one item for each name (`E4-025`). To use only the first ones, take a slice: `[number a, number b] = row[1~2]`.
- **New: the same brackets in `loop each`.** `loop each [str name, number score] in rows do:` takes each row apart. Over a map, `loop each [str item, number count] in stock do:` gives the key and its value, as they were when the loop began. `loop each str item in stock do:` gives the keys, as before.
- **New: `+=`, `-=`, `*=` and `/=`.** `total += price`, `counts[word] += 1`, `self.balance -= amount`. The result is that of `place = place + (value)`, for a variable, a list item, a map entry and a field, with the same types and the same errors.
    - The place is looked up once: in `items[next()] += 1`, `next()` runs one time.
    - They are statements and give no value. There is no `++`, `%=` or `**=`; the message for each says what to write.
    - `xs += [4]` makes a new list, as `xs = xs + [4]` does. To change a list for every name that refers to it, use `add 4 to xs`.
- **Fixed: a list could end up inside itself.** `g[1] = g[1] + g`, which adds a list to one of its own items, gave an item that contained itself. It holds the old item, as it should. 8.0.0 has the mistake too.
- **The check before a run** knows both statements. It reports a list written in the program that has another number of items than there are names, a loop over a map with other than two names, and a wrong type in any of them.
- **The IDE:**
    - **Problems:** a long message goes on in the next line instead of being cut off. Messages can be selected and copied, with Ctrl+C or the right-click menu, one or all of them. The code of the error stands beside the place, and the arrow keys and Enter go to a problem.
    - **Fixed: no cursor in the editor or the terminal, whatever was clicked.** It happened when Windows brought the window back without activating it, for example by showing the desktop twice, and ended only when the window was minimised once more.
    - **Fixed: a minimised window came back black** and drew itself from there, which could be seen well on a busy computer. It is shown when it is drawn.
    - **Fixed:** the explorer read and filled the whole tree again each time the window came to the front. It does so when the folder has changed.
    - **Fixed:** after a change of the theme the cursor of the terminal could not be seen until the next command.
    - The outline shows the names in brackets, and there are hints for the methods of such variables.
- **The formatter** writes `x += 1` and `[number a, str b] = f(1)`.
- **Smaller than it would be:** code that hardly ever runs, such as the printers of `--ast` and `--bytecode`, is compiled for size. So `cuffc` for Windows is only 4 KB larger than 8.0.0. Programs run as fast as before: on 22 small ones the number of instructions is the same to within 1.2%.
- **For C++ hosts:** the syntax tree has the statement `UnpackStmt`, `AssignStmt::compound`, `LoopStmt::names` and the expression `AgainExpr`. Nothing else changes for a host.
- **Tests.** The second interpreter of `tests/reference_fuzz.py`, `fuzz.py` and `check_fuzz.py` know both statements; the first found the mistake above. `fuzz.py --old VERSION` compares with a build of that version. New cases cover the order in which the parts of a place run, shared lists, constants, `with`, mistakes that are caught, loops over maps that change, and values nested a hundred thousand deep.
- **Documentation.** The language reference has a section about several variables from one list; the grammar, the guide, the cookbook, the FAQ, the error catalogue and the pages about the machine follow. The examples use the new forms, and `03_decisions_and_loops.cuff` and `04_functions.cuff` explain them. Design notes, item 103.
- **Checked:**
    - The whole suite (755 tests on Linux, 753 on Windows) on Windows and Linux with GCC, on Linux with Clang, as C++20 and C++23, without optimisation, under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`, looking for cycles at nearly every step, on the machine's other routes and for processors with fused multiply-add. All 442 programs of the suite with Visual C++ and on 32-bit Windows, and the 144 that print a result on Linux with musl. Everything compiles for macOS. The WebAssembly module with 136 programs and 275 errors. The shell, the formatter and the IDE with their own tests.
    - 16,000 random programs with the new statements against the second interpreter, 36,000 changes of places deep in lists, maps and objects against the same change written out step by step, 4,500 damaged programs, and 1,200 programs before and after formatting: no difference, and every report names a place in the text. 5,000 programs for the check: it refused none that runs.
    - 5,000 random programs without the new statements against 8.0.0: the same output and the same reports.
- **Not checked:** running on Android and ARM Windows, and installing with the installer.

---

## v8.0.0 - 2027-01-01

## Description

This version makes a constant read-only as a whole, whatever it holds, gives `loop repeat` a step, and works out programs that compute a lot in less time.

- **Changed: what belongs to a constant cannot be changed, at any depth and under any name.** Until now each type had a rule of its own: the lists inside a constant list could be changed, a constant map could be changed through another variable, and a constant object by its own methods and in a `with` block. All of these are `E4-003` now.

    ```cuff
    constant Player HERO = Player("Ann")
    HERO.score = 5          note: an error, as before
    with HERO do:
        score = 5           note: an error now
    end
    HERO.win()              note: an error now, if `win` changes a field
    ```

    - A constant has a value of its own. What a variable, a list or an object also holds is copied when the constant is created, all the way down, as a constant list always was at the top. So a constant that is made from an object is another object.
    - `copy(HERO)` gives an ordinary value, and everything in it can be changed, at any depth. A copy of ordinary values shares what is inside, as before.
    - The value of a constant field becomes read-only when `init` has returned. Until then `init` can build it up, also a list, which it could not add to before.
    - The check before a run reports what is certain: changes through the constant's name at any depth, and in a `with` block on it.
    - **What to do with a program that stops here:** if the value is meant to change, declare it without `constant`. If only the copy should change, make one with `copy`.
- **New: a step for `loop repeat`.** `loop repeat number i = 0 ~ 100 by 25 do:` counts 0, 25, 50, 75, 100, and `10 ~ 1 by -3` counts 10, 7, 4, 1. The step says which way to count, so a range with a step can be empty: `1 ~ length(items) by 1` does not run when there are no items. Without a step nothing has changed: `1 ~ 0` still counts down and runs twice.
    - The step is a whole number other than 0. It is worked out once, after the two ends.
    - `by` is no reserved word. A variable, a field or a function may be called `by` as before.
- **Better: the answer to a loop that counts down by accident.** `items[i]` in a loop from 1 to the length of an empty list ended with "index 1 is out of range (length 0)". There is a hint with it that says why, and what to write.
- **Faster: programs that compute.** A program that draws a landscape pixel by pixel takes 20 to 25% less time. `math_floor`, `math_min`, `math_clamp` and the other functions of numbers are worked out without the cost of a call when all their arguments are numbers, also in the form `x.floor()`. `1 - x` and `2 * x` take one step instead of two, and so does storing a checked value in a new variable. Other programs take the time they took.
- **Changed for C++ hosts: a library function refuses a number that is not finite.** A program cannot make one, but a host can hand in a list that holds infinity or NaN. `math_floor` and others gave such a number back, `math_sign` answered 0 for NaN, and `math_to_fixed` had undefined behaviour for infinity. Every library function that takes a number, or works out one from a list (`list_sum`, `list_average`, `math_min`, `math_max`), reports `E4-025` and says what it got: "math_floor() expects argument 1 to be a finite number, got NaN". Host functions get the number as it is.
- **Smaller: `cuffc` for Windows** by 11 KB, although there is more in it.
- **New in the IDE:** a loop that would count down over an empty list is marked in amber while you write, with a Quick Fix that adds `by 1`. It is an advice and no mistake, and nothing is said when the text tests the length first. `by` and `as` have the colour of the other words of the language.
- **The formatter** writes a step as `by -3` and `by (n - 1)`.
- **For C++ hosts:** whether a list, a map or an object belongs to a constant is `Counted::constant`, in place of `ValueList::isConstant`. The table of library functions has a type of its own, `NativeTable`.
- **Tests.** The second interpreter of `tests/reference_fuzz.py`, `fuzz.py` and `check_fuzz.py` know the step and the new constants. New cases cover every way to a constant's value, shared and circular values, copies, and loops with a step at the ends of the range of numbers; `depth.py` makes constants of values nested a hundred thousand deep, and the memory test makes them while memory runs out.
- **Documentation.** The language reference, the guide, the error catalogue and the pages about the machine follow the changes. The examples `03_decisions_and_loops.cuff` and `05_lists_and_maps.cuff` show them. Design notes, item 102.
- **Checked:**
    - The whole suite (725 tests) on Windows and Linux with GCC, on Linux with Clang, as C++20, under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`, looking for cycles at nearly every step, on the machine's other routes, for processors with fused multiply-add and without the libraries that can be left out, and on macOS and Linux on ARM64 in CI. All 416 programs of the suite with Visual C++ as C++17 and C++20, on 32-bit Windows and Linux and on 64-bit Linux with musl. The WebAssembly module with 123 programs and 235 errors. The shell, the formatter and the IDE with their own tests.
    - 30,000 random programs against the second interpreter, 9,000 of shared and circular constants against a model in Python, and 2,500 of loops with a step against Python's `range`: no difference. 14,000 programs in which every line is reached: the check refused none that runs. 5,000 damaged programs: every report names a place in the text.
    - 5,000 random programs without the new syntax and the new rules, and 1,500 that call the functions of numbers with every kind of value, against 7.0.1: the same output and the same reports.
- **Not checked:** running on Android and ARM Windows, and installing with the installer.

---

## v7.0.1 - 2026-12-30

## Description

This version corrects mistakes. The check before a run kept some working programs from starting, an error that was raised again lost the place it came from, and a loop could lose memory. The answers to mistakes in the syntax are clearer, the IDE has seven faults less, and tests that could not fail do their work. The language is that of 7.0.0, and no program has to be changed.

- **Fixed: the check refused programs that work.** A handler (`or_else do:`) or a `with` block has names of its own, and may declare one that a variable outside, or a member of the object, has as well.
    - When that declaration stood behind an `if`, in a loop or further down, the check took every use of the name for the new variable, and reported mistakes that do not happen, such as `'add ... to' requires a list, got number`. It now says nothing where the name can still mean the one outside.
    - A handler that uses a variable of a module and later declares one of that name was refused as well.
    - What the check finds elsewhere is the same, and `--no-check` is not needed for such programs any more.
- **Fixed: `fail err` lost the place of an error that the program had raised itself.** An error raised with `fail "text"` or `fail Kind(...)`, caught, and raised again was reported at the second `fail`, and the calls it came out of were gone. It is reported where it was raised first, with every call, as an error of the engine already was:

    ```text
    ERROR: [E7-001] Program Error at line 2, column 5
      |
    2 |     fail "no file " + name
      |     ^^^^ no file a.txt

      in load, called from:
        line 4: load("a.txt") or_else as Error err do:
        line 6: fail err
    ```

    - 7.0.0 gave line 6 and nothing else, while `err.line` said 2. Now the two agree.
    - The handler of an outer call receives the same object again, also for an error of the engine such as `1 / 0`, where it was a copy.
    - An error whose message a handler has changed is a new one, reported at the `fail`, as before.
- **Fixed: a loop could lose memory.** Making an object with the wrong arguments, caught by an `or_else` in a loop, left an argument behind that was never freed. A program that did so 300,000 times took 28 MB, and takes 7.
- **Fixed: a `pure` function could not raise `Error("text")`,** nor an error of a class that extends `Error`, though `fail "text"` was allowed, which is the same. For a class whose own `init` is not pure, the message says that, and no longer suggests to mark the class as pure, which is not possible.
- **Fixed: `file_read` gave nothing for the files of a Linux system.** What is in `/proc` came back as an empty text, and what is in `/sys`, such as the temperature of a Raspberry Pi, as `empty`, since the system states another size for such a file than it has. A file is read to its end. The limit for the size of a text holds for what is read, also while another program writes to the file.
- **Better answers to mistakes in the syntax.** Each of these was reported before too, but with a message about something else, or at another place:
    - one `end` too many, an `else` after the `end` of its `if`, an `or_else` on a line of its own, and a second `or_else` for one statement;
    - a comment that is never closed, now reported where it begins, and a quote or a bracket that is missing further up. A bracket left open in front of a `print` was answered with the hint to write `print` with brackets;
    - a reserved word as the name of a parameter or a field (`number end = 1` in a class), and `x in xs` as a condition;
    - curved quotes, names in other letters than the English ones, and the spaces that come along when text is copied from a web page or typed with an input method for Korean or Japanese. They look like nothing, so the message names them: `Unexpected character U+00A0`.
- **Smaller: `cuffsh` for Windows has 2.4 MB instead of 5.3,** and for Linux 1.5 instead of 1.7. The shell is built with the flags of `cuffc`, and programs run as fast in it.
- **Fixed in the IDE:**
    - A file was opened with the cursor at its end, while the status bar said line 1.
    - The red number of an empty line stayed after its problem was gone.
    - Adding a library put the `use` into the handler of a `use ... or_else do:` above it.
    - Enter over a selection took the indentation of the last line of the selection, not of the first.
    - Backspace in an indentation goes back to the level before, and not always four spaces.
    - Lines of a program's own output such as `3 | text` looked like links to a line.
    - A file with both kinds of line ends was saved with those of Windows throughout. It is saved with the kind that most of its lines have.
- **New in the tests: a second interpreter.** `tests/reference_fuzz.py` runs random programs with `cuffc` and with an interpreter of 1,100 lines of Python that was written from the language reference alone, and wants the same output and the same error at the same line. Until now every random test compared the engine with itself. It found most of the faults above, and runs in CI and in `run_all_tests`.
- **Fixed in the tests: some could not fail.**
    - `depth.py`, `check_fuzz.py` and `fuzz.py` passed with an engine that does nothing.
    - A case without a file of its expected output passed. An error code counted wherever it stood in the output, and has to be that of the first error, with the exit status 1. The runner for Windows did not tell capital letters from small ones.
    - Three tests failed for another reason than the one they were named after.
    - The tests of the shell compare `cuffsh` with `cuffc` on every script on Linux and macOS too, with the exit status. The tests of the IDE count an error in the window as a failure.
    - The workflow that starts jobs again which got no machine failed itself when somebody had started them by hand.
- **Faster: the test suite** takes less than half the time, since four unit tests are compiled at once (`UNIT_JOBS`). The checking build (`CUFF_VM_CHECK`) also stops when a value is written over that still has to be let go of.
- **For contributors:** the signs and the reserved words are two lists in `common/Token.h`, from which the tokens, their names and the table of the lexer are made; a new word was written in three places before. A command-line flag of the engine is one entry of `engineOptionList` with its name, its value, its help and what it does. A whole number is read by one function (`numtext::readCount`) in the flags, in the port of an address, in `DLC:pack` and in the shell.
- **Documentation.** The installation guide says which Linux systems the released programs need: Ubuntu 24.04, Debian 13, Fedora 40 or later. The limitations say that Windows paths of more than 260 characters are not opened. The language reference, the pages on classes, errors and `DLC:filesystem`, the internals of the check and the testing guide follow the changes. Design notes, item 101.
- **Checked:**
    - The whole suite (704 tests) on Windows with GCC, on Linux with GCC and Clang and on Linux on ARM64, under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`, looking for cycles at nearly every step, on the machine's other routes, for processors with fused multiply-add, without the libraries that can be left out, and on macOS in CI. The cases also with Visual C++ (C++17 and C++20), on 32-bit Windows and Linux and with musl, and on the WebAssembly module.
    - More than 40,000 random programs against the second interpreter: no difference. 40,000 damaged programs under the sanitizers: every report names a place in the text. 13,500 programs given to one engine in pieces, and 4,000 with their classes and functions in modules: the same as in one piece. 10,000 programs whose statements run again and again: none keeps more memory. 180,000 damaged JSON, CSV and number texts: read or refused as Python does.
    - Programs take the time they took in 7.0.0; only to catch an error that was raised with `fail` takes 0.4 microseconds more. The IDE with 15,000 random edits: undo, redo, colours, line numbers and the position are right after each.
- **Not checked:** running on Android and ARM Windows.

---

## v7.0.0 - 2026-12-28

## Description

This version looks a program through before it runs and refuses one with a mistake that is certain, lets a function say what it returns, and lets an error pass a handler that is not for it.

- **New: the check before a run.** A name that nothing declares, a `str` stored in a `number`, a call with the wrong number of arguments: such mistakes are found before the program does anything, also in a function that is rarely called. Every mistake is reported, not only the first, with the code and the text that the run would have given, and `Check Error` in the headline.
    - Only what fails whenever it is run is reported. A value of the type `any`, an item of a list and the result of a function without a return type can be anything, so nothing is said about them, and values are left to the run: `1 / 0` is no mistake of the check. Neither is what an `or_else` would catch.
    - A program that uses modules is checked once the last of them is loaded, and each module when it is loaded. In `cuffsh` every entry is checked.
    - `--no-check` (`cuffc` and `cuffsh`) switches it off. `cuffc --check` does the check alone and does not run the program; a file that only declares things is taken for a module there, whose names may come from the program that loads it. A program of 48,000 lines takes 5 ms longer to start; for a small one there is no difference that can be measured. Programs run as fast as in 6.14.0.
    - [The check before a run](https://github.com/cuffscript/cuffscript/blob/main/docs/reference/check.md) lists what it finds.
- **New: return types.** `func number area(number width, number height) do:` says that the function gives a number, with the type before the name as in every other declaration. Another value, or none, is `E4-045`. The type can be left out, and `any` is the same as none. For an `async` function it is what `await` gives. `init` has none.
- **Changed: an error passes a handler that is not for it.** `print(1 / 0) or_else as NotFound e do:` raised `E4-020` about the type of `e`, and the division by zero was lost. The error now goes on as it was, with its place and its backtrace, to the next handler that takes it.
- **Changed: a program that has always had a certain mistake in it no longer starts,** where it used to run up to that line. Correct the line, or run the program with `--no-check`, with which every error comes when its line runs, as before.
- **Better hints.** Words and signs of other languages (`null`, `for`, `elif`, `len(x)`, `xs.push(1)`, `x += 1`, `!=`, `# text`, `-> number`) are answered with what to write in CuffScript, a function whose library is missing with the library, `max` with `math_max`, and a variable of the form `a: number` with the right order.
- **Fixed: the report of an error in a very long line held the whole line,** however many megabytes a program written by a tool has in one. Of a line of more than 300 bytes the part around the place is shown.
- **Less memory:** a statement of a program takes 152 bytes of the syntax tree instead of 240. A program with 1.5 million statements needs 8% less memory in all.
- **The IDE** shows every mistake of the check while you type, not only the first syntax error, and knows return types in its outline, hints and jumps.
- **New in the IDE: the check at hand while you write.** Resting the pointer on an underline shows the message and the hint. F8 and Shift+F8 go from problem to problem, and the numbers of their lines are red. **Quick Fix** (Ctrl+.) adds a missing `use` or `global`, corrects a misspelt name, puts in `self.` or parentheses, and turns `null`, `int` or `len` into the word that CuffScript has.
- **Faster: the IDE in larger files.** Colouring after a pause in typing takes less than half the time (4,500 lines: 0.1 seconds instead of 0.26), because only what changed is coloured again. Problems appear 0.3 seconds sooner, and a step of the wheel scrolls one and a half lines instead of one on Windows.
- **Fixed in the IDE: an underline did not come back** when Undo restored the text it was on.
- **For C++ hosts:** `Engine::run` and `execute` check a program first; `Options::check` switches that off. `Engine::check(source)` checks without running. `run(source, dir, true)` says that no other text follows, so that names that only a function uses are checked as well. The npm package has `cuffCheck(source)`. `libraryOfFunction` is gone (`signatureOf` in `check/Signatures.h` has more), and in the syntax tree the place of a type is `TypeSpec::loc`.
- **Tests.** A unit test calls every library function with every type of value and compares the outcome with what the check knows about it. `tests/check_fuzz.py` makes programs in which every line is reached and wants each one that is refused to fail; it runs in CI. A build with `CUFF_VM_CHECK` lets a program run in spite of the check and stops when something works that was refused. Every error case runs with the check and without it.
- **Documentation.** New pages for the check in the reference and the internals; the language reference, the guide and the error catalogue follow the changes. Design notes, item 100.
- **Checked:** the whole suite (697 tests, the error cases with the check and without it) on Windows with GCC and Visual C++, on Linux with GCC and Clang and on Linux on ARM64, under AddressSanitizer and UndefinedBehaviorSanitizer, looking for cycles at nearly every step, on the machine's other routes, for processors with fused multiply-add, without the libraries that can be left out, and on macOS in CI. The cases on 32-bit Linux, and the new calls of the WebAssembly module. 65,000 random programs in which every line is reached: the check refused none that runs. 39,500 random programs on five builds, most with `CUFF_VM_CHECK`: no difference. 3,000 against 6.14.0: the same output and the same errors, but for one line of a hint. The largest programs (16 MB), and programs made to slow the check down: its time grows with the size of the program. LogSieve, a program of four files, gives the same reports and passes its 153 tests.
- **Not checked:** running on Android and ARM Windows.

---

## v6.14.0 - 2026-12-27

## Description

This version makes everyday ways of building texts and lists fast at any size, and adds the two things that a report printed as text was missing. Programs behave as they did in 6.13.1.

- **New: `math_to_fixed(x, digits)`** in `DLC:math`, as a method `x.to_fixed(digits)`: a number as text with a fixed count of decimals, for amounts of money and columns that line up. `(2.5).to_fixed(2)` is `2.50`. It rounds as `math_round` does, and the decimal mark is a point in every locale.
- **New: `list_sort_by` sorts a list of lists by a position:** `list_sort_by(rows, 2)`, or `-1` for the last. With `map_entries` that puts a map in the order of its values: `map_entries(counts).sort_by(2).reverse()` has the largest first. A position that a list does not have is `E4-008`, and position 0 is `E4-007`. A number was an error there before (`E4-005`).
- **Faster: joining more than one thing in a statement.** `s = s + to_str(i) + ","` copied `s` on every pass, so a long loop took time with the square of its length. The parts are joined first and added to `s` where it is. The same goes for lists, for `s = f"{s}{i},"`, and for fields and items of any depth. 100,000 passes of the first take 0.02 seconds instead of 3.6. Every error is the same, at the same place, and leaves `s` as it was.
- **Faster: taking items from the front of a list.** `remove at 1 from queue` moved all the other items up. It moves none, so a list works as a queue: 80,000 items are taken in 0.03 seconds instead of 3.1. Removing elsewhere moves the items on the shorter side.
- **Faster: `loop each` over a map that stops early.** It copied every key before the first pass, and reads them from the map as it goes. The loop still visits the keys that the map had when it began.
- **Faster: `split`, `replace`, `replace_all`, `find`, `find_all` and `count` with a pattern that is only characters,** such as `p","` or `p"\."`: from two to five times. Other patterns start faster on Windows.
- **Changed for C++ hosts: `ValueList::items` is a `cuff::ItemVector<Value>`** and no longer a `std::vector<Value>`. It has the same members and turns into a `std::vector` and back, so `list->items.push_back(...)`, indexes and loops stay as they are. Code that names the type of a non-const reference to it has to change (`auto &items = list->items;`).
- Programs that do none of this take the time they took in 6.13.1. Of a set of twenty, only the one that counts the words of a text changed: it takes a quarter less.
- **Tests.** Cases for parts that share, change or fail while a text or a list is being added to, for queues, and for loops that change the map they walk. A unit test compares `ItemVector` with `std::vector`, and four more operations are checked for time that grows with the size and not its square. The build with `CUFF_VM_CHECK` takes the new ways at every size, so the whole suite goes through them. The expected outputs have the same line ends in every checkout (`.gitattributes`), so the suite for Linux runs on a checkout made on Windows.
- **Documentation.** The library pages, the cookbook and the FAQ show fixed decimals and the largest entries of a map, and the word frequency example sorts them. How it works, the bytecode page and the limitations follow the changes. Design notes, item 99.
- **Checked:** the whole suite (425 tests) on Windows with GCC and Visual C++, on Linux with GCC and Clang, under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`, looking for cycles at nearly every step, on the machine's other routes, for processors with fused multiply-add, and on macOS in CI. The test programs and examples also ran on the WebAssembly module. Random programs aimed at the new ways, against a build that copies everything: no difference, on 32-bit Windows too. A C++ host that changes a map while the program walks it, and walks that end in every way there is, under AddressSanitizer and ThreadSanitizer. Every case, example and error file, and 2,500 random programs, against 6.13.1: the same output and errors, except for what is new. `math_to_fixed` against Python's `decimal` on 180,000 numbers.
- **Not checked:** running on Android and ARM Linux or Windows.

---

## v6.13.1 - 2026-12-26

## Description

- **Fixed: `+` could change the variable on its left.** In `b.text = own + "!"`, where `b.text` already held the same text as `own`, the text was added to where it was, and `own` changed too. The same happened with a list (`b.items = xs + [1]`), and when a function assigned to a global from a variable of its own that held the same value. The result is a new value again, and only the place that is assigned to changes. Texts were affected since 6.3.0, and lists since 6.9.2.
- **Faster: adding to a list or a text inside a map or a list.** `m["k"] = m["k"] + [x]` copied the whole list every time, so a long loop took time with the square of its length. It is added to where it is when nothing else holds it, at any depth (`report["a"]["b"]`), as variables and fields already were. Adding 40,000 items this way takes 0.02 seconds instead of 2.5. The same goes for a field of a global object written from a function.
- **Tests.** A case for every kind of place and for values that something else holds, and a check that the time grows with the size and not its square.
- **Documentation.** How it works and the bytecode page say which places are added to where they are. Design notes, item 98.
- **Checked:** the whole suite (417 tests) on Windows with GCC and Visual C++, on Linux with GCC, with Clang for processors with fused multiply-add, under AddressSanitizer and UndefinedBehaviorSanitizer, and on the machine's other routes, and on macOS in CI. The test programs and examples also ran on the WebAssembly module. Random programs against a build that never adds in place, and against 6.13.0 for every other operator, `add`, `remove` and their errors: no difference.
- **Not checked:** running on Android and ARM Linux or Windows.

---

## v6.13.0 - 2026-12-26

## Description

This version is about speed. Programs behave as they did in 6.12.1, apart from the faults listed as fixed, and run about twice as fast on Windows and one and a half times as fast on Linux, start included, on a set of twenty programs.

- **Faster: texts, lists, maps and objects.** A value takes 16 bytes instead of 24, and copying one no longer uses an instruction meant for several threads. `cuffc` and `cuffsh` have a memory allocator of their own for small blocks. On Windows these two were most of what such programs spent their time on.
- **Faster: code outside of functions.** A loop at the top level costs what the same loop costs in a function.
- **Faster: arithmetic, comparisons and loops.** Variables declared `number`, and whatever else can only be a number, are calculated with without looking at the type each time. `%` on whole numbers no longer divides 64-bit integers.
- **Faster: calls.** A call checks once what cannot change between calls. This covers functions, methods, making objects, and library functions, which read their arguments where they are.
- **Faster: `rows[i][j]`, `self.items[i] = x`, `add x to self.items`,** `loop each`, comparisons with a literal such as `x is "a"`, and f-strings.
- **Faster: showing and reading numbers with a fraction,** about ten times. The text is the same.
- **Faster: starting `cuffc` on Windows.** Of the 8 ms that a one-line program took beyond what Windows takes to start any program, 2.5 are left. `cuffc`, `cuffsh` and `cufffmt` no longer load `shell32.dll`.
- **Faster: writing a lot of output into a file on Windows.**
- **Fixed: a long row of tasks, each with the one before it in its result, ended the process.** `last = next_step(last)` some ten thousand times, and letting the last one go, overflowed the machine's stack.
- **Fixed: a task's error that was awaited more than once collected the calls of every `await`** in its backtrace. Each `await` has a backtrace of its own.
- **Fixed: `file_move` on Windows gave `false` now and then for a file just written,** while a virus scanner had it open. It keeps trying for a few tenths of a second.
- **Fixed for C++ hosts: running out of memory while the source text is copied** threw `std::bad_alloc` out of `Engine::run`, `execute` and `parse`. It is an `Outcome` with `E6-003`, like running out anywhere else, and an `Outcome` for which there was no memory at all carries `[E6-003]` instead of an empty text.
- **Fixed: strict builds (warnings as errors) with Clang for Windows and with 32-bit Visual C++** stopped at a warning.
- **Changed for C++ hosts: `Value::asList()` and `asMap()` give a `Ref`** and no longer a `std::shared_ptr`. It is used the same way and turns into a `std::shared_ptr` where one is asked for, and `makeList(std::make_shared<ValueList>())` works as before. Code that spells the old type as a non-const reference has to change. The count is not made for several threads: engines that run at the same time on different threads must not share a value, not even a text.
- **New for C++ hosts: `engine/ProgramAllocator.h`,** the allocator of `cuffc`, for programs that do little besides running scripts.
- **Changed: a default value or a `to_str` that calls itself without end nests a little deeper before `E4-017`,** since a level takes less of the stack.
- **Tests.** Two programs for what this version could have broken: expressions whose functions change the variables already read, and places in the code that meet something else on every pass. Unit tests for lists that a host keeps a pointer to, for the text of numbers, and for memory that runs out at each allocation of a program in turn. A case with 100,000 tasks in a row. Two new build switches for tests, `CUFF_VM_CHECK` and `CUFF_FAR_GLOBALS`, both used in CI.
- **Documentation.** The bytecode page describes the new instructions, how calls settle and what the compiler works out about registers. Design notes, item 97, has the measurements and what was tried and left out.
- **Checked:** The whole suite (416 tests) on Windows and on Linux with GCC and Clang; under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`; looking for cycles at nearly every step with every name looked up at run time; through a `switch` with `CUFF_FAR_GLOBALS`; and for processors with fused multiply-add. The task and thread tests under ThreadSanitizer. The cases, on 32-bit Windows and Linux, with musl, with Clang for Windows, and with Visual C++ (64 and 32 bits, and as C++20). The WebAssembly module on every case. Compiled without warnings for ARM (32 and 64 bits, Linux; 64 bits, Windows) and for macOS. Every case, example and error file, and some 25,000 random programs and sessions, against 6.12.1, on the builds made along the way: the same output and the same error reports, to the byte, except for what is listed as fixed. The libraries against Python on 250,000 questions. The remainder on more than 100 million pairs, and four million numbers with what printf writes. **Not checked:** running on macOS, Android and ARM.

---

## v6.12.1 - 2026-12-25

## Description

- **New in the IDE: the parameters of a call while you type it.** Typing `(` or `,` shows the function's parameters below the line, with the one being written marked, and what the function does. It knows the built-in and library functions, and the functions, classes and methods of the file and of the modules it uses, with the comment above them. **Edit > Show Parameters** (Ctrl+Shift+Space) opens it for the call the cursor is in, and Escape closes it.
- **New in the IDE: Insert, in the right-click menu.** Keywords, types, the functions of the file, the built-in functions and those of every library, with their parameters. A library function brings its `use` line along.
- **Changed: Autocomplete knows the functions and classes of the file and its modules,** and offers methods after a dot. Its menu shows every match, no longer the first thirty.
- **Changed: Enter follows brackets.** After a bracket that stays open the next line is one level deeper, and after the last one is closed it is back at the level of the statement.
- **Fixed: Ctrl+C or Ctrl+X with nothing selected emptied the clipboard.**
- **Fixed: Enter and Paste at the bottom of the editor moved the cursor out of sight.**
- **Fixed: one Undo took back every line typed since the last deletion.** It takes back one line. A paste over a selection is one step, where it was two.
- **Fixed: shortcuts such as Ctrl+S did nothing while Caps Lock was on.**
- **Fixed: Enter indented after a comment that ends in `do:`,** and did not after `do:` with a comment behind it.
- **Fixed: completing a word on a line with an emoji damaged the line.**
- **Fixed: the Outline showed only `(` for parameters written over several lines,** and an `end` in the path of a `use` ended the function around it. In the editor, a member such as `m.end` is no longer coloured as a keyword, and the path of a `use` is one colour.
- **Fixed: the column in the status bar counted an emoji twice,** and the Problems panel named the wrong menu for choosing the compiler.
- **Fixed: a new file was numbered by all open tabs:** "Untitled 7" beside six saved files. It counts those without a file.
- **Internal: the source of the IDE is divided.** `ide/ide.py`, one file of 7,800 lines, starts the package `ide/cuffide/`: plain functions that need no window (the language, what a program declares, error reports, files, search), and one file for each part of the window. `docs/internals/source-map.md` lists them.
- The engine, the shell, the formatter and the language are those of 6.12.0.
- **Tests.** The IDE test covers all of this, and takes neither the keyboard nor the clipboard of the computer it runs on.
- **Documentation.** The IDE's guide describes the new parts. What the IDE knows of the functions is generated from the reference (`ide/cuffide/functions.py`), and the documentation check compares them. Design notes, item 96.
- **Checked:** the IDE test on Windows 11 and on Ubuntu under WSL; every method of the divided source against the old file, and both driven through the same seventy steps; and the hint, Enter, completion and Undo at 5,000 random places of the programs of the repository. **Not checked:** macOS.

---

## v6.12.0 - 2026-12-25

## Description

- **Changed (behavior change): `+`, `-`, `*` and `/` refuse a result that is too large for a number,** with `E4-025`, as `**` and the libraries already did. They used to give infinity, which a program can neither write nor test for, and which turned into "not a number" later on. A number in a program is always finite: `list_sum` and `list_average` follow the same rule, and so does what a C++ host puts in (`Engine::set` and `Engine::call`, `E4-025`; a host function that returns such a number, `E4-042`). `list_sort_by` refuses a "not a number" inside a list that a host made, as `list_sort` did. A division by zero is still `E4-006`.
- **Fixed (behavior change): `add` and `remove` could change what lies inside a constant map or object.** `KM["a"][1] = 5` was refused and `add 5 to KM["a"]` was not. Nothing can be changed through the name of such a constant (`E4-003`). A constant list protects itself and not what lies in it, as before.
- **Fixed (behavior change): a child class could declare a field with the name of a method it inherits,** which hid the method. It is `E4-037`, as the reverse already was.
- **Fixed (behavior change): the path in `use NAME from PATH` lost its spaces,** so `./my lib` loaded a module from `./mylib`. A path ends at the first space, and what follows it can be an `or_else`: `use extra from ./lib or_else do:` was a syntax error. A folder called `end` can be named.
- **New: a path in quotes.** `use extra from "./my lib"` reaches a folder whose name has a space or a letter that is not English, which could not be named before.
- **New: inside brackets a line may break anywhere.** This held for calls, lists and maps, and only around their commas. It holds for every bracket, so a long condition or calculation can be put into parentheses and a parameter list can be written one per line. When a bracket is never closed, the error points at the end of the line that was left open.
- **Fixed: `list_range` with decimal steps gave another last digit on some processors** (ARM, Apple silicon among them, and builds for newer x86 processors): the item of `list_range(-0.3, 0.3, 0.1)` next to zero was `2.77555756156289e-17` there and `5.55111512312578e-17` elsewhere. It is the second everywhere.
- **Fixed: a declaration that failed kept the value of the round before** when it ran again in a loop and its `or_else` let the program go on. The name is `empty`, as it is the first time.
- **Fixed: the indentation of a line inside brackets was checked like that of a statement.** A list, map or call over several lines may be indented in any way; some layouts were refused with "inconsistent indentation".
- **Fixed: a brace inside a string inside an f-string ended the expression.** `f"{names['}']}"` works.
- **Fixed: a multi-line comment ended inside a longer word,** such as `legendnote`. Only the word `endnote` ends it, in the engine, the IDE and the formatter.
- **Fixed: very long numbers in text were slow to read on Windows, or refused.** The time grew with the square of the number of digits: 400,000 digits took six seconds and take less than a hundredth of one.
- **Fixed: `list_range` stopped one step early and `math_log(x, base)` missed whole results** by the rounding of a division. `list_range(0, 0.3, 0.1)` ends with `0.3`, and `math_log(243, 3) is 5` is `true`.
- **Fixed: on Linux the IDE opened with an editor of six lines,** and the terminal had the rest of the window. A window that grew gave its new room to the terminal, on Windows too. The terminal has a height of its own, and the editor gets everything else.
- **Fixed: `cuffc ""` ran what came on standard input.** It reports that it cannot open the file.
- **Fixed: `cufffmt` counted an `end` in the path of a `use` as the end of a block** and indented the lines after it wrongly. An assignment whose place spans several lines is laid out like any other statement.
- **Fixed: `str_pad_left`, `str_pad_right`, `str_from_char_code` and `type_of` could not be called as methods,** which the language reference says of every such function. `"7".pad_left(3, "0")` and `x.type_of()` work.
- **Fixed: hints that could not be followed.** A call of `str_upper` without its library says `add 'use DLC:string'`, `string x = "a"` lists the types there are, a field or method used without `self.` in a method is pointed out, and `not ready` says to write `!ready`.
- **Fixed: messages named one thing in several ways, and said "a empty value".** An object goes by the name of its class (`cannot add Player and number`), and a constant is `constant 'NAME'` whatever is done to it. Error codes are the same, except that two parameters of one name are `E2-010`, as every other name declared twice.
- **Faster: calls of library functions, lists, text and maps** take 2 to 9% fewer instructions. Arithmetic pays for its check: a loop of nothing but `+ - * /` takes about a tenth more.
- `cuffc` is a little smaller than 6.11.3 on Windows and on Linux.
- Apart from these changes, the language, the libraries and their results are those of 6.11.3.
- **Tests.** Twelve new cases and error cases cover the changes above, and the unit tests for syntax, text and embedding, the formatter's cases and the IDE test are extended. `Sanitizers` compares random programs with a build that uses fused multiply-add.
- **Documentation.** The pages follow the changes, and were read against the engine from the first to the last: statements that earlier versions had left behind are corrected, among them how to loop over a map, when a function may be declared again, and recipes that failed on a list of one item. Design notes, item 95.
- **Checked:** every suite on Windows 11 (MinGW-w64) and on Ubuntu under WSL, the IDE included; for macOS everything was compiled and nothing run; the test cases with MSVC, with Clang, with fused multiply-add, in WebAssembly and under AddressSanitizer and UndefinedBehaviorSanitizer; the task, thread, network and embedding tests under ThreadSanitizer; 32,000 random programs against a second interpreter written from the language reference; 990 statements of the reference tried one by one; 70,000 library calls against Python; every library function with every mix of up to three extreme values; and the new code broken on purpose in 37 places, to see that a test notices.

---

## v6.11.3 - 2026-12-24

## Description

- **Changed (behavior change): `str_upper` and `str_lower` convert the letters of every script that has two cases,** as Unicode 17 maps them, one character to one character. They knew English, Latin up to Extended-A, Greek and Cyrillic, so half of a Vietnamese word changed. A letter whose capital does not turn back into it is converted too: `str_upper("ışık")` is `IŞIK` and was `ıŞıK`; the same goes for the long `ſ`, the micro sign `µ`, Greek symbol forms such as `ϑ`, and `str_lower("İ")`, which is `i`. Every other letter that was converted before gives the same result.
- **Changed (behavior change): the `i` flag of a pattern ignores case in every script.** `"ПРИВЕТ" matches p"привет"i` is `true`, and it holds for characters, sets, ranges and `[one:...]`. English letters stay among themselves: `p"[a-z]+"i` accepts nothing it did not accept before, such as the Kelvin sign, which Unicode counts as a `k`.
- **Changed (behavior change): `[phone]` takes telephone numbers of any country,** such as `+82 10-1234-5678`, `+1 (212) 555-0100`, `(02) 1234-5678`, `020 7946 0958` and `01 23 45 67 89`. Every number it accepted before is still accepted. It checks how a number is written and not whether it exists; the four forms are in the pattern reference. To accept the numbers of one country only, write their shape.
- **Fixed (behavior change): `[phone]` found numbers inside longer runs of digits.** `find` took `234-5678-9012` out of the card number `1234-5678-9012-3456`. A number neither begins nor ends inside a longer run of digits.
- **Fixed: `p"[url]"i` did not take `HTTPS://`.** The flag reaches the scheme.
- **Faster: searching for `[phone]`, `[int]`, `[float]`, `[email]` and `[url]`** skips the places where none of them can begin: 1.4 to 16 times faster in a text of 1 MB. Patterns and conversions of English text cost what they did. Converting Russian text takes about a fifth longer and ignoring its case about a third.
- `cuffc` is 0.6% larger on Windows, for the case tables.
- Apart from these changes, the language, the libraries and their results are those of 6.11.2.
- **Tests.** Two new cases cover letter case and telephone numbers. The pattern test takes every pair of cases of every letter as a character, in a set and in a choice, and compares the case tables with a hash of JavaScript's. The comparison with Python adds letters whose cases differ in length, and gives random telephone numbers to `[phone]` and to a second statement of its rule.
- **Documentation.** The pattern reference describes the forms of `[phone]` and which letters `i` counts as the same; the string library, the guide and Known limitations follow. Design notes, item 94.
- **Checked:** every suite on Windows 11 (MinGW-w64) and on Ubuntu under WSL, except that the documentation, coverage, path and IDE tests and the macOS compile check ran on Windows only; the test cases under AddressSanitizer and UndefinedBehaviorSanitizer and with an MSVC build; 3,000 random programs against 6.11.2, with the same output; random patterns against Python's `re`, also under the sanitizers; the case of every character up to U+1FFFF against JavaScript; the new code broken on purpose in thirty places, to see that a test notices; the built IDE on both; and the WebAssembly module in Node.js.

---

## v6.11.2 - 2026-12-23

## Description

- **Fixed: `DLC:network` lost an answer that came before the whole request was sent.** A server that refuses a large body, with `413` for instance, answers and closes the connection or stops reading. The request failed with "connection error while sending the request", or waited fifteen seconds and timed out. The client reads while it sends, and the answer is returned like any other. When a server closes at once without reading what was on its way, Windows can still discard the answer; that is `E4-028`.
- **Fixed: some programs took far too long to read, and `--timeout` does not cover reading.** The time grew with the square of the number of variables in one scope, of the parameters of a function and of the expressions in one f-string: 90 KB of `{1}` in one f-string took nine seconds. It grows with the length of the program, whatever the program is made of; the largest source file allowed is read in about three seconds.
- **Fixed (behavior change): a program with CRLF line ends could give other results than the same program with LF.** A line break after a backslash in a string, and any line break in a pattern, kept its carriage return, so such a pattern did not match a line break. A line break inside a literal is one line feed, however the file ends its lines.
- **Fixed: an error inside an f-string of several lines was shown at the beginning of the string** when the file had CRLF line ends. It is shown where it is.
- **Fixed: a file whose line ends had been converted twice (`\r\r\n`) was refused** with "unexpected indentation" after a blank line in a block. It runs, and `cufffmt` writes it back with CRLF.
- **Fixed (behavior change): `path_normalize("./C:/x")` gave `C:/x`,** which is an absolute path. A relative path stays relative: the result keeps its `./`, and so does that of `path_relative`. `DLC:filesystem` refused such a path before and still does.
- **Fixed (behavior change): `csv_write` followed by `csv_parse` lost a byte order mark** at the beginning of the first field. Such a field is written in quotes.
- **Fixed: the IDE said it had deleted a folder link (a junction on Windows) and had not.** It removes the link and leaves the folder it leads to. An item that cannot be deleted is reported. Search in Files does not follow such a link.
- **Fixed: the IDE coloured the text after `endnote` as code** where the engine ignores it, after a comment that began on a line of its own.
- **`cuffc` is a little smaller** than in 6.11.1, and runs programs at the same speed.
- Apart from these fixes, the language, the libraries and their results are those of 6.11.1.
- **Tests.** The syntax test compares programs with LF, CRLF and doubled line ends and times programs with 100,000 parameters, expressions and blocks; the network test has servers that answer early, in four ways; the IDE test deletes links and removes its own temporary folders; the shell's random-input test can run more than two hundred trials; the engine's suite on Windows leaves no programs behind in the temporary folder.
- **Documentation.** The language reference says what happens to the text after `endnote` when the comment began behind code, and that a line break in a literal is one line feed. Resource limits and Running untrusted scripts say what `--timeout` does not cover: one long library call, and reading the program. `from_json("-0")` is `-0`, which prints as `0`; the reference said it became `0`. Continuous integration and Releasing say that the scheduled retry of jobs without a machine can take hours.
- **Checked:** every suite on Windows 11 (MinGW-w64), and on Ubuntu under WSL all but the macOS compile check, which ran on Windows; the suite under AddressSanitizer and UndefinedBehaviorSanitizer, with cycle stress, with names looked up at run time, with `switch` dispatch and without `network` and `hardware`; the task, thread and network tests under ThreadSanitizer; the cases with an MSVC build; 1,500 random programs against 6.11.1, with the same output; random patterns against Python's `re` and random paths, also under the sanitizers; the IDE test on Windows and Linux; and the WebAssembly module in Node.js.

---

## v6.11.1 - 2026-12-22

## Description

- **Changed: `cuffc` exits without taking the program apart.** When the script has ended, `cuffc` writes out what is left of its output and exits, and the operating system takes the memory back at once, instead of freeing every value, syntax tree and compiled function one by one. A program that builds large structures no longer pays for them a second time on the way out: the pattern and JSON benchmark runs 18% fewer instructions. A build with AddressSanitizer still destroys the engine, so the teardown stays tested. A host that embeds the engine is not affected.
- **Changed: map lookups with a `str` key use its cached hash.** `map_has_key`, `contains` on a map, `remove "key" from map` and assignment to a full map hashed the key again. Maps run 4% fewer instructions and text 7%; calls, loops, lists, objects and the other libraries are within 1% of 6.11.0.
- **Added: the engine and the three programs compile with Microsoft Visual C++,** with `/W4 /WX /permissive-`, as C++17, C++20 and later. The engine undefined `TRUE`, `FALSE` and `IN` after `<windows.h>`, which broke `<winsock2.h>`; the tokens are `KW_TRUE`, `KW_FALSE` and `KW_IN`, and nothing is undefined. The Windows libraries the engine and the programs need are named in the source with `#pragma comment`, so an MSVC command line lists none. A host using `TokenType::IN`, `TRUE` or `FALSE` uses the new names.
- **Fixed: on MSVC, a nested run that ran out of stack crashed** with a stack overflow instead of reporting `E4-017` (`to_str` of objects with `to_str` nested deeply, default arguments calling deeply). MSVC keeps the frames that threw until a `catch` block ends, so each nested run that threw the error again inside its `catch` kept all the deeper frames; it throws it again after the block. GCC and Clang builds are unchanged.
- **Changed: the IDE is smaller.** The single-file program no longer carries modules it never imports (`ssl` and `hashlib` with OpenSSL, `decimal`, `lzma`, `bz2`, `socket`, `unicodedata`); on Windows it is about a quarter smaller. Its temporary file names come from `os.urandom` instead of `secrets`.
- **Fixed: `DLC:network` took any `Transfer-Encoding` that contained the word `chunked` for the chunked coding,** such as `notchunked` or `gzip, chunked`, and misread the body. Only `chunked` itself is accepted, in any case; `identity`, which old servers send, means no coding; anything else is an error. Reported and fixed by Parsa Eynali ([#119](https://github.com/cuffscript/cuffscript/issues/119), [#120](https://github.com/cuffscript/cuffscript/pull/120)).
- **Fixed (behaviour change): a response that is cut short is an error.** When the server closed the connection before the number of bytes in `Content-Length` had arrived, the request succeeded with the part that had come. It is `E4-028`, as it already was for a chunked body.
- **Fixed: connecting could take longer than the time for the whole request** when a host name had many addresses that did not answer: each had its own connect timeout. The addresses in a site's own NAT64 prefix, `64:ff9b:1::/48`, count as private.
- **Fixed (behaviour change): a set with characters beyond ASCII never matched.** `p"[가나]"`, `p"[가-힣]"` and `p"[é]"` matched nothing, with no error, and `p"[!가]"` matched `가`. A set takes any character, and a range runs over Unicode code points.
- **Fixed: `[email]` could take quadratic time, outside the time limit.** Searching a long run of letters took from seconds to half a minute, where the limit is five seconds; it takes milliseconds. The other presets scan a long run once as well, and what they scan counts against the limit.
- **Fixed: `cuffc` ended with status 0 when its output could not be written,** as on a full disk. It reports `the output could not be written` on standard error and ends with status 1, or with the script's own status when that is not 0.
- **Fixed: messages about a character of several bytes showed only its first byte,** in `from_json` and in pattern errors.
- **Fixed: the IDE could empty a script when the disk was full.** The save fails with a message and the file stays as it was.
- **Fixed: the IDE froze for good on a program that prints without end,** such as `loop while true do: print("x") end`, so that not even **Stop** answered. The program waits for the terminal, and the window stays usable.
- **Fixed: closing the IDE while a program ran could leave its temporary file behind,** a new file saved on Linux or macOS was readable by its owner only, and a script whose name starts with `-` was read as an option.
- **CI.** A new workflow, `Retry Unassigned Jobs`, starts the jobs again that GitHub had no machine for ("The job was not acquired by Runner", mostly on macOS), up to three times, when nothing else in the run failed. `IDE Build` runs the new IDE test. `PR Conflict Check` is gone. `Build and Test` on Windows compiles `main.cpp` as C++20 and the embedding example as C++17 with MSVC, builds `cuffc` with it and runs the suite on that build.
- Apart from these fixes, the language, the libraries and their results are those of 6.11.0.
- **Tests.** `ide/tests/run.py` is the IDE's first test: a save on a full disk, a program that prints without end, and closing while a program runs. The pattern comparison with Python makes sets with characters beyond ASCII; the network test covers transfer codings, short bodies, the time for connecting and private IPv6 addresses.
- **Documentation.** Building has a section on building with MSVC, and the platforms table, Installation, Embedding and Continuous integration mention it; the `cuffc` reference says how it exits; Continuous integration says what the rules of `main` require and why "Require code scanning results" keeps a pull request from a fork from being merged; Testing describes the IDE test; the network, pattern and `cuffc` references say what changed; the design notes give the reasons and record the measurements and what was tried and not kept.
- **Checked:** every suite on Windows 11 (MinGW-w64), and on Ubuntu under WSL all but the macOS compile check, which ran on Windows; the suite under AddressSanitizer and UndefinedBehaviorSanitizer, with cycle stress, with names looked up at run time and with `switch` dispatch; random programs on those builds, and random patterns against Python's `re`, also under the sanitizers; the IDE test on Windows and Linux, and on the IDE of 6.11.0, where it fails; `cuffc` with its output on a full device; `cuffc` with MSVC. Before the fixes above were made: the task tests under ThreadSanitizer, the suites on MSVC builds, `cuffsh`, `cufffmt` and the embedding example with MSVC, and the engine as C++17, C++20 and C++23 with GCC and Clang. On GitHub every workflow passed for this commit: the suites on Linux, macOS and Windows, the MSVC step, the IDE test, and the Android build, which is compiled and not run. The macOS jobs passed after Retry Unassigned Jobs had started them again.

---

## v6.11.0 - 2026-12-20

## Description

- **Added: `cufffmt`, the formatter.** It rewrites CuffScript source in the house style of the examples and the documentation: four-space indentation by block, one space around operators and after commas, no space inside brackets, and trailing comments lined up. Only the whitespace between tokens changes; every literal and comment keeps its text and every line keeps its line number. Before anything is written, the result must parse to the same tokens and the same syntax tree as the input, differ from it only in whitespace, and format to itself; a file that fails a check, or does not parse, is reported and left as it is. `cufffmt app.cuff` prints the result, `cufffmt -i src/` rewrites the files that change, `cufffmt --check .` lists the files that would change (exit status 1); printing more than one file is refused, since the texts could not be told apart. It lives in `formatter/`, beside `cli/`, with its own build scripts (`formatter/build.sh`, `formatter\build.bat`), tests and README.
- **Added: the IDE formats.** **Edit > Format Document** (Shift+Alt+F) lays out the open file with `cufffmt` as one step that Undo takes back, keeping the cursor on its line. A file with a syntax error, or a result that fails a check, is left alone and the status bar says why. The IDE finds `cufffmt` as it finds `cuffc` (`CUFFFMT_PATH`, beside `cuffc`, beside the IDE, `formatter/`, `PATH`). Its About box shows the version.
- **Added: the npm package formats too.** `mod.cuffFormat(source)` returns `{ success, text, error }`, with the same checks as `cufffmt`, and `mod.cuffVersion()` returns the engine's version.
- **Changed: the version is set in one place, `VERSION.txt` at the root.** The Windows installer and the IDE's About box read it. `engine/Version.h` keeps a copy, so that the engine needs nothing outside `engine/`, and gives `cuff::kVersion` and its parts `kVersionMajor`, `kVersionMinor` and `kVersionPatch`, read from it at compile time, so a host can check the engine it is built with (`static_assert(cuff::kVersionMinor >= 11)`); `CuffEngine.h` includes it. `cuffc --version` is new, and `cuffsh`, `cufffmt` and the npm package's `cuffVersion()` show the same number. `npm/package.json` keeps the other copy, because npm reads only that file. `sync-version.py X.Y.Z` writes all three; `sync-version.py` alone shows them and fails when a copy differs, as the documentation check does. `cli/Version.h` is gone.
- **Added: the Windows installer installs `cufffmt`** beside `cuffc` and `cuffsh`, and puts it on the `PATH` with them.
- **Added: the installer asks before it replaces a newer version.** When the installed CuffScript is newer than the setup, it asks first, with **No** as the default, which closes the setup with nothing changed. A silent setup replaces it without asking.
- **Added: the uninstaller asks for CuffScript to be closed first.** When `cuffc`, `cuffsh`, `cufffmt` or the IDE is running from the install folder, it offers **Retry** and **Cancel** instead of leaving the running files behind. A silent uninstall stops with exit code 1 and removes nothing.
- **Added: a link to the documentation site** in the Start menu, and the releases page as the installer's update link.
- **Fixed: the IDE froze when it ran a script from a folder it cannot write to,** such as the examples of an all-users installation under `Program Files`. The run wrote its temporary copy of the script with Python's `tempfile.mkstemp`, which on Windows takes a denied create for a name clash and tries thousands of other names. The IDE creates the file itself and stops at the first refusal; a saved tab with no changes runs from its file, so nothing is written beside it; unsaved changes in such a folder are refused with a message that says to save the script elsewhere or undo the changes; and a file whose name is not ASCII is passed by its own name when no copy can be made. Saving into such a folder reports the error at once instead of freezing the same way. The installation guide and the examples' README note that `15_files.cuff` and `20_bmp_image.cuff` write a file beside themselves and need a folder you can write to.
- **Changed: each program has its own workflow.** `Formatter Build and Test` builds and tests `cufffmt` on Linux, macOS and Windows and under AddressSanitizer and UndefinedBehaviorSanitizer, and compiles it as C++17, C++20 and C++23; `IDE Build` compiles `ide.py` and builds the IDE with PyInstaller on Linux and Windows; the build of `cuffsh` without `network` and `hardware` moved from `Build and Test` to `REPL Build and Test`, and `Build and Test` no longer builds the shell on Windows. A push that changes only `formatter/`, `ide/` or those programs' workflows no longer starts `Build and Test`; a pull request always does.
- **Changed: two test programs wrote a slice as `t[1 ~ 3]`;** they are formatted as the house style writes it, `t[1~3]`. Their output is the same.
- **Fixed: a batch file checked out with LF line ends could be misread by `cmd`.** `.gitattributes` gives every `.bat` file CRLF, and `VERSION.txt` and the formatter's expected results LF.
- **Fixed: two sentences of the installer's documentation were written twice** (a table row in Building and a sentence in Installation).
- The language, the libraries and what `cuffc` and `cuffsh` do with a program are those of 6.10.0.
- **Changed: the documentation check fails when a file in `engine/` includes one outside it,** so that the engine keeps working from its folder alone.
- **Tests.** The formatter suite (`formatter/tests/run.py`, the suite `formatter` of `run_all_tests`) checks expected results; requires every program under `examples/` and `tests/` to be formatted already, apart from those listed in `formatter/tests/unformatted.txt`; rewrites the whitespace between the tokens of those programs at random, leaving strings and comments alone, and requires each rewrite to format back to the program; and checks the command line. `tests/unit/embedding_test.cpp` checks that the version's parts agree with it. The documentation check builds `cufffmt` for its help text, and the macOS compile check includes it.
- **Documentation.** A new reference page, [`cufffmt`](https://github.com/cuffscript/cuffscript/blob/main/docs/reference/cufffmt.md), with the options, the style rules, the checks and what the formatter cannot do; the C++ API has a section on the version. Building, Installation, Getting started, the IDE guide, Testing, Continuous integration (a section for each workflow), Code style, Documentation, Releasing, the source map, the architecture, the design notes and the READMEs describe the formatter, the version file and the installer's new steps, and the README shows the badges of the two new workflows. Building notes that removing an install for all users leaves an empty folder in `Program Files`, as Inno Setup's uninstaller does.
- **Checked:** every suite on Windows 11 and on Ubuntu under WSL, and the formatter suite under AddressSanitizer and UndefinedBehaviorSanitizer; about 3,500 random rewrites of the repository's programs format back to the program; the formatter and `cuffc` compile as C++17, C++20 and C++23 with GCC and Clang; `cuffFormat` and `cuffVersion` in the WebAssembly build under Node; the IDE's Format Document on a real editor (formatted in one Undo step, a syntax error left alone, no formatter found); Run on the installed examples under `Program Files` (a saved tab runs, a changed one is refused at once), on a changed tab that loads a module, and on a file with a Korean name. The installer on Windows 11: an install over 6.10.0 for all users; for the current user over one for all users; an older setup over 6.11.0 (it asks first); the uninstaller with `cuffc` running, silent (exit code 1, nothing removed) and by hand (**Retry** asks again while it runs, **Cancel** removes nothing, and with it closed the uninstall goes on and removes everything). **Not checked:** a real Mac, Android, the new workflows on GitHub's runners, and the IDE's Shift+Alt+F pressed on a keyboard (the command was run directly).

---

## v6.10.0 - 2026-12-19

## Description

- **Changed: the Windows installer removes a CuffScript that is already installed, as a step of the setup.** After **Install** is chosen and before any file is copied, it runs the old install's own uninstaller, whether CuffScript was installed for the current user or for all users, so a file that the new version no longer has does not stay behind and the two install modes do not end up side by side. The **Ready to Install** page lists what will be removed. Removing an install for all users asks for administrator rights.
- **Added: the installer asks for CuffScript to be closed first.** When the IDE, `cuffsh` or `cuffc` is running from the folder about to be removed, it names the program and offers **Retry** and **Cancel**; Cancel stops the setup with nothing changed. A silent setup stops instead, with exit code 7, rather than leaving the running files behind and waiting on them.
- **Fixed: `tools/docs.py check` also read the copies of the documents in `.claude/worktrees/` and `.venv`,** and reported problems that were not in the project's documents.
- The language, the libraries and the programs are those of 6.9.2.
- **Documentation.** Building and Installation describe the removal step.
- **Checked** on Windows 11: an install over 6.9.2 for the current user, with the IDE running (the setup asked to close it, then removed 6.9.2 and installed 6.10.0), a silent install with nothing running, and a silent install with the IDE running (exit code 7, the installed version left as it was); and earlier, an install for the current user over 6.7.0 installed for all users, which removed it after asking for administrator rights. `tools/docs.py check` passes apart from the changelog that the release adds.

---

## v6.9.2 - 2026-12-19

## Description

- **Security: text that grows as it is written could pass the string limit.** `to_json` of a string of control characters (each written as six bytes; reported in cuffscript/cuffscript#112), `to_str` and f-strings of a large list, `csv_write` of a row of many large fields, `replace` with a long rest of the text, and error messages that quoted a whole value made strings longer than the 128 MiB limit, or held far more memory than that before they looked. A script could use this to make the engine take several times the memory its limits promise. Each is refused with `E4-026` while it is written; `print` writes a list or map whose text would pass the limit cut short with `...`. `from_json` of a long array and `split` could make a list a little past the collection limit, and no longer can.
- **Fixed: `split` ignored the pattern's flags.** `split("aXbxc", p"x"i)` cut only at the `x`.
- **Fixed: with the `i` flag, a negated set took the letters it should leave out.** `p"[!ab]"i` matched `a`. It leaves out both cases of a letter, as JavaScript does.
- **Fixed: after an empty match the search went on one byte later.** `replace_all("가나", p"", "-")` wrote dashes inside the two syllables, which is broken UTF-8, and `find_all` and `count` gave one empty match for each byte instead of each character.
- **Changed: patterns with one repeat after another are much faster.** A log line read with many `[any]+` captures between literals made the matcher try every way of dividing the line among them. It skips the places where what follows a repeat cannot begin, and, outside a repeated group, does not try the rest of the pattern again from a place it has already failed from. LogSieve on 20,000 lines of an access log: 15 to 18 seconds before, about 1 second after, on Windows. Such a line that does not fit gives no match where it ran out of the step budget (`E3-101`). No answer changes.
- **Changed: `xs = xs + more` adds to the list in place** when nothing else holds it, as `t = t + more` does for text. Building a list of 80,000 items that way took 21 seconds and takes 0.05. A second variable, an element, a `loop each` over the list or a caller that passed it keeps what it had.
- **Changed: catching an error from a library function costs less.** A program that catches 16,000 runs 16% fewer instructions.
- **Changed: an error message quotes at most 100 characters of a value,** a key that is not in a map or a text that is not a number, so it does not grow with the data.
- **Added: the IDE's terminal edits its input line as a text box does.** Select all and delete, typing over a selection, Ctrl with Backspace, Delete and the arrows for words, Shift with Home and End, Ctrl+X, Escape, and a click that puts the caret in the line. Only the part of a selection on the input line is deleted; Delete and Ctrl+X took earlier output with it.
- **Changed: the Windows installer removes a CuffScript that is already installed** before it copies anything, for this user and for all users, so no file of an older version stays behind and the two install modes do not end up side by side. Removing an install for all users asks for administrator rights.
- **Added: `tests/regex_fuzz.py`,** which gives random patterns and texts to the engine and to Python's `re` and wants the same answers. `Build and Test` runs it on Linux, macOS and Windows, `Sanitizers` on the sanitizer build, and `run_all_tests` as the suite `patterns`. It found the three pattern faults above.
- **Changed: the workflows use `actions/checkout@v7` and `actions/github-script@v9`,** which run on Node 24; v4 and v7 ran on Node 20, which GitHub is retiring.
- **Documentation.** The pattern reference says how empty matches, negated sets with `i` and the matcher's record of failures work; the language reference says what happens to text past the string limit and how messages quote values; the IDE guide has a table of the terminal's editing keys; Testing and Continuous integration describe the new test.
- **Checked:** every suite on Windows 11 and on Ubuntu under WSL, the engine suite under AddressSanitizer and UndefinedBehaviorSanitizer and with a cycle search at every step, the tasks and threads tests under ThreadSanitizer, the suite on the builds that look names up at run time, dispatch through a `switch` or leave every library out, C++20 and C++23 with GCC and Clang, and a compile of everything for both kinds of Mac. 3,000 random programs give the same output on 6.9.1 and 6.9.2 and on all three builds; 27,000 random patterns give Python's answers, 9,000 of them on a build that records failures from the first step, and 3,000 under the sanitizers. **Not checked:** a real Mac, Android, and the WebAssembly build beyond compiling it at release.

---

## v6.9.1 - 2026-12-15

## Description

- **Added: a test that looks for ways out of the sandbox.** `tests/sandbox_fuzz.py` makes random folders with links that lead out, in circles or nowhere, and compares what `DLC:filesystem` reaches by random paths with what Python's `os.path.realpath` says. `Build and Test` runs it on Linux, macOS and Windows, and `run_all_tests` as the suite `sandbox`.
- The language, the libraries and the programs are those of 6.9.0.
- **Checked** on Windows 11 and on Ubuntu under WSL: no difference on 1.5 million random paths, and the test fails on engines that have the sandbox faults fixed in 6.9.0 put back.

---

## v6.9.0 - 2026-12-15

## Description

- **Added: `list_sort_by(list, key)` in `DLC:list`,** also as a method, `people.sort_by("age")`. It sorts a list of maps by the value of a key, or a list of objects by a field, and gives a new list. Items with equal values keep their order, so a list is sorted by two things by sorting twice.
- **Added: `--allow-read <path>` and `--allow-write <path>`** for `cuffc` and `cuffsh` (`Engine::Options::allowRead` and `allowWrite` for a host). They let `DLC:filesystem` reach folders or files outside the script's own, by absolute paths, to read them or to change them as well. Each may be given more than once. Without them nothing changes, and modules are still loaded from the script's folder or `--root` only.
- **Security: a link inside the script's folder could be used to leave it.** If the folder holds a link that leads out, `DLC:filesystem` could read and write what it leads to, and `use ... from` could load modules from there. On Linux and macOS it took a path with a folder that does not exist, or that may not be looked into, in front: `none/../link/file`. On Windows it took a junction, the kind of link that `mklink /J` makes. All of these are refused, as the link by itself was. A script cannot make a link, so a folder without links that lead out was not affected. Earlier versions have the fault; if you run scripts you did not write, upgrade.
- **Changed: a path through a link whose target does not exist is `E5-008`,** not only one that ends at it.
- **Fixed: on Windows, a file name that is not UTF-8 ended the program** with an internal error that `or_else` could not catch. It is a name like any other, with `U+FFFD` for what cannot be read.
- **Changed: a path with a zero byte, or the name of a Windows device such as `NUL`, is `E5-008`** in `DLC:filesystem`. The system read the first only up to the zero byte, and the second is not a file.
- **Documentation.** The filesystem reference says how a host opens other folders, the list reference how records are sorted, and the cookbook has a recipe for it.
- **Checked** with every suite on Windows 11 and on Ubuntu under WSL, under sanitizers, on the builds that look names up at run time, dispatch through a `switch`, search for cycles at every step or leave libraries out, by comparing builds on 6,600 random programs, by compiling for macOS, and by comparing the sandbox with Python on 1.8 million random paths.

---

## v6.8.0 - 2026-12-15

## Description

- **Added: `network_request(method, url [, headers [, body]])` in `DLC:network`.** It makes a request with `GET`, `HEAD`, `POST`, `PUT`, `PATCH`, `DELETE` or `OPTIONS`, with headers given as a map from names to `str` values. A `User-Agent`, `Accept` or `Content-Type` of the script's replaces the library's. The headers that decide where a request goes and where it ends (`Host`, `Content-Length`, `Transfer-Encoding`, `Connection` and their like) stay the library's, and giving one is `E4-025`, as is a name or a value that would break the header line.
- **Added: response headers.** The map that `network_get`, `network_post` and `network_request` return has a fourth key, `"headers"`: a map with the names in lowercase. A header that came more than once is joined with `, `, and `set-cookie` with line breaks. The other keys are unchanged; a program that prints the whole map prints one key more.
- **Added: `hash_url_encode(data)` and `hash_url_decode(text)` in `DLC:hash`.** Percent-encoding (RFC 3986) for text that goes into a URL: everything but ASCII letters, digits, `-`, `.`, `_` and `~` becomes `%XX`. Decoding takes either case, is `E4-025` for a `%` without two hexadecimal digits after it, and leaves a `+` as it is.
- **Security: a script's headers do not follow a redirect to another server.** When a redirect changes the host or the port, only headers that describe the request go along (`Accept...`, `Content-...`, `User-Agent`). `Authorization`, `Cookie` and headers of any other name, such as `X-Api-Key`, are left out for the rest of the chain.
- **Fixed: `204` and `304` responses could wait for the time limit.** They have no body, but the client waited for the server to close the connection; they are complete once their headers are read. The same holds for the answer to `HEAD`.
- **Fixed: an interim response was taken for the answer.** A server that sent `100 Continue` or `103 Early Hints` first gave a result with that status. Interim responses are passed over for the one that follows.
- **Faster: text that is not ASCII.** `loop each` over such a `str` counted from its start for every character, so 200,000 characters took more than 40 seconds; they take 0.03. Overlapping slices (`s[i~i+2]`) and loops that go backwards did the same, and asking for the `length` of a text while adding to it counted all of it each time. Each of these takes time in proportion to the length. What they give is unchanged, damaged UTF-8 included, and a `str` takes no more memory, except an index of a sixteenth of the text at most, made when a program goes back in a long one.
- **Faster: `list_unique` of lists, maps and objects.** It compared every pair; 24,000 lists took 20 seconds and take 0.01. What it keeps is unchanged.
- **Faster: a response in many small chunks** no longer moves the rest of its buffer after each one.
- **Added: `run_all_tests.sh` and `run_all_tests.ps1`.** One command builds `cuffc` and `cuffsh` and runs every suite, or the ones it is given by name, and ends with a table of the results.
- **Added: a check that everything compiles for macOS, from Windows or Linux.** `tests/macos/compile.py` uses Zig to compile and link every program for Apple silicon and Intel. It runs nothing.
- **Documentation.** The security policy says which version is supported and how to report a vulnerability, privately; what to switch off and limit for scripts you did not write is a guide of its own, [Running untrusted scripts](guide/untrusted-scripts.md). The design notes hold the decisions in force, by subject; the record of how each was made is kept as an archive. Facts that several pages explained are explained in one place, with links from the others, and the table of library sizes, which had to be measured again by hand, is gone.
- **Checked** with every suite on Windows 11 and on Ubuntu under WSL, with sanitizers on Linux, and by compiling for macOS.

---

## v6.7.1 - 2026-12-13

## Description

- **Fixed: `to_json` lost digits of numbers.** A number was written as `print` shows it, in at most 15 significant digits, so `0.1 + 0.2` became `0.3` and `123456789012345678` became `1.23456789012346e+17`, and reading the JSON back gave a different number, although the JSON reference said it gives back an equal one. A whole number smaller than 10<sup>15</sup> is written as before; any other number is written with as few digits as read back as the same number (`0.30000000000000004`), as JavaScript and Python write JSON. **Behavior change:** the JSON text of such a number is longer. `print` is unchanged.
- **Fixed: `math_round(x, digits)` could change a number that already had no more digits than asked for, and round the wrong way next to a half.** `math_round(391759.450851423, 10)` gave `391759.4508514231`, and past 2<sup>52</sup> the last bit of the number changed in about one case in eight, so the documented advice to round both sides before comparing could fail. It rounds the stored number exactly, halves away from zero; compared with exact decimal rounding on 24,000 numbers, every result agrees. **Behavior change** for the numbers that were rounded wrongly. The math reference shows what rounding the stored number means (`2.675` rounds to `2.67`).
- **Fixed: `str_upper` and `str_lower` left much of Greek and Cyrillic as it was.** Letters beyond the basic Greek and Russian alphabets, such as the Ukrainian `ґ`, the Kazakh `ө` and `ү` and the archaic Greek letters, are converted, up to the end of the Cyrillic Supplement. A capital that does not lower back to the letter it came from (`ϑ`, as `ı`, `ſ` and `µ` already) is left as it is. **Behavior change** for those letters.
- **Security: a response whose headers never end is refused.** `DLC:network` bounded each header line and the body, but not the number of header lines, or of trailers after a chunked body, and kept them all, so a server could grow the client's memory for as long as a request may last. The status line, the headers and the trailers together count against the response size limit, and a response past it is `E4-028`.
- **Fixed: the usage text of `cuffc` and `cuffsh`.** `cuffsh --help` had a word of one line on the next, and both programs ended the line about a script's arguments mid-sentence. `--root` is described as the folder for both `use ... from` and `DLC:filesystem`, and `--allow-private-network` as opening every address that is not public, not only three kinds.
- **Changed: `DLC:filesystem` takes less space.** Its functions are registered as one kind of callable instead of thirteen: its share of `cuffc` on Linux fell from 39.4 KB to 22.7 KB, and `cuffc.exe` is 17 KB smaller. It behaves as before.
- **Documentation.** A page for the desktop IDE, written from its code: starting it, which `cuffc` it uses, editing, the explorer, search, outline and problems, running a program and the terminal's `%` commands. Corrected: the class reference said that objects in a cycle are not freed before the program ends (they are, while it runs); the WebAssembly binding was described as two calls returning two fields (there are three, returning `success`, `error`, `exited` and `exitStatus`); the error model, the source locations, the shell's architecture, the engine's README and the extending guide named files and classes the engine does not have; the source map lacked `PackDLC.h`, `HardwareDLC.h`, `DesktopHardware.h`, `tests/fuzz.py` and the `ide/`, `installer/` and `android/` folders. Reference pages no longer carry history ("up to 5.x", "before 6.2.0"). Continuous integration describes `.workflowignore` and Releasing how a release uses it; Contributing lists `tests/coverage.py` among the checks; the npm README describes the engine's pipeline as it is and points to `sync-version.py`. The JSON, math, string, network, known-limitations and security pages describe the changes above, and Building's table of library sizes is measured again. Design notes, section 88, records the reasons.
- **Checked.** On Windows 11 (MinGW GCC 16): the whole suite (380 tests), `cuffsh`'s checks, `tools/docs.py check` and `tests/coverage.py`. On Ubuntu under WSL (GCC 15): the whole suite, the documentation check with the binaries, `cuffsh`'s interactive suites, and the suite under AddressSanitizer and UndefinedBehaviorSanitizer with leak detection, again with the cycle search at every step, on the machine that looks names up at run time and on the one that dispatches through a `switch`; the tasks test under ThreadSanitizer; and `tests/fuzz.py` on 6,500 programs, with no difference. With Clang 21: the strict flags for C++17, 20 and 23 and the whole suite. The WebAssembly module, built for Node, gives the same results for the changed tests. `to_json` was compared with Python's `json` on 5,000 numbers and `math_round` with Python's `Decimal` on 24,000, `str_upper` and `str_lower` with Python on every code point up to U+052F; number output, dates, CSV and `%` were compared with Python too and agree. **Not checked:** a big-endian machine, and Android on a device.

---

## v6.7.0 - 2026-12-12

## Description

- **Added: `DLC:pack`, for binary formats.** `pack_encode(format, values)` lays numbers and bytes out field by field, the way the headers of BMP, WAV and PNG files, network messages and the records of C programs lay them out, and `pack_decode(format, data [, position])` reads them back from any byte position. `pack_size(format)` gives the bytes a format takes, and `pack_length(data)` the bytes that data holds, which `length` (it counts characters) does not. A format is one field name or a list of them: `u8` and `i8`; `u16`, `u32`, `u64`, `i16`, `i32`, `i64`, `f32` and `f64` followed by `le` or `be`; `bytesN` (exactly N bytes), `strN` (text padded with zero bytes) and `padN`. Every field wider than a byte names its byte order, so a format gives the same bytes on every machine. Data is a `str` of bytes, as `file_read` gives it, or a list of numbers from 0 to 255, as in `DLC:hash`. Nothing is wrapped or rounded away unless the program chose it: a number outside its field, a 64-bit value past 2<sup>53</sup> and a float that is NaN or infinite are `E4-025`. See [the pack reference](reference/dlc/pack.md).
- **Added: `examples/20_bmp_image.cuff`**, which writes a small picture as a BMP file and reads its header back, and a cookbook recipe that stores numbers in a binary file.
- **Fixed: the test runners left out examples whose names do not start with 0 or 1.** `tests/run.sh` and `tests/run.ps1` ran only `examples/0*` and `examples/1*`, so a twentieth example would have passed without being run. They run every numbered example.
- **Fixed: in WebAssembly and on 32-bit Android, a position past 2<sup>32</sup> found an item.** A list, text or match position was cut to 32 bits before it was compared with the length, so `items[4294967297]` of a list of three gave `items[1]` instead of `E4-008`; slice bounds and `remove` at a position went the same way. `str_pad_left` and `str_pad_right` cut a width past 2<sup>32</sup> likewise and gave a shorter string; such a width is `E4-026`, as on a 64-bit machine. The size checks of the libraries take sizes as 64-bit numbers, so a size cannot be cut short on its way to them.
- **Fixed: `input()` gave a byte order mark as part of the first line.** A file saved with a BOM (as Notepad can) or text piped by Windows PowerShell 5.1 with UTF-8 output gave the first line an invisible character, so it was not equal to the same text written in the program. A BOM at the start of the first line `input()` reads is dropped, as one at the start of a program is.
- **Fixed: the Windows test runners put a byte order mark before every program's input.** Under Windows PowerShell 5.1 on a console in code page 65001, `tests/run.ps1` and `cli/tests/run_tests.ps1` started each program with a BOM on its standard input, which failed the `cuffsh` check for piped input that starts with one and could have hidden other faults. They send exactly the bytes of the test, and a new command-line case in both runners checks that `input()` reads what was sent.
- **Changed: `csv_write` is about 10% faster.** It writes a text field from where it is instead of copying it first.
- **Changed: `DLC:hash` and `DLC:pack` share the code that reads a bytes argument.** It moved to `engine/dlc/DLCCommon.h`, so a build can leave out either library and keep the other. What `DLC:hash` gives and the errors it raises are unchanged.
- **Documentation.** A reference page for `DLC:pack`. The library rules, the known limitations and the README name it. The language reference says that `input()` drops a byte order mark. Building lists what each library adds to `cuffc`, measured again with GCC 15 (`DLC:pack` is 28.5 KB, 2.3%). Design notes, sections 86 and 87, record the reasons for the design and what the review found.
- **Checked.** The whole suite on Windows 11 (MinGW GCC, 380 tests) and on Ubuntu under WSL (GCC 15, 380 tests), `cuffsh`'s checks on Windows and its interactive suites under WSL (71 and 40 checks, and 60 fuzz trials), `tools/docs.py check` and `tests/coverage.py` (158 of 158 functions), and the strict flags with GCC for C++17, 20 and 23. Under WSL: the suite with AddressSanitizer and UndefinedBehaviorSanitizer (leak detection on, and again with the cycle search at every step), the tasks test with ThreadSanitizer, the suite on the `switch` machine and on the one that looks names up at run time, `tests/fuzz.py` on 4,400 programs and 16,000 random `DLC:pack` calls; nothing was reported and the builds agreed on every program. Builds without `DLC:hash`, without `DLC:pack` and without every library that can be left out passed their suites. The WebAssembly module, built for Node, ran the tests of `DLC:pack`, `DLC:hash` and `DLC:string` and the 32-bit cases. `DLC:pack` was compared with Python's `struct` on 9,383 values and byte strings across all eighteen number fields, both byte orders, the ends of each range and random float bit patterns, with no difference; the PNG chunk in the test has the known CRC-32, and Pillow reads the BMP file the example writes pixel for pixel. **Not checked:** Clang (not installed here; CI runs it) and a big-endian machine (the byte order is computed with shifts and does not depend on the machine's).

---

## v6.6.0 - 2026-12-04

## Description

- **Added: a Windows installer.** `cuffscript-6.6.0-windows-x64-setup.exe` installs `cuffc`, `cuffsh`, the IDE and the numbered examples. By default it installs for the current user without administrator rights; an install for all users can be chosen instead. It puts the install folder on `PATH`, opens `.cuff` files in the IDE, and adds Start menu shortcuts for the IDE, the shell and the examples. Uninstalling removes its own `PATH` entry and file association and leaves the rest of `PATH` as it was. It is built from `installer/cuffscript.iss` with Inno Setup 6.3 or later; see [Building](contributing/building.md#the-windows-installer).
- **Fixed: `cuffc.exe` did not start on a machine without MinGW.** It was linked against MinGW's `libstdc++`, `libgcc_s` and `libwinpthread` DLLs, so a copy taken to another computer stopped with a missing-DLL error. `Makefile.win` links it statically, as `cli\build.bat` already did for `cuffsh.exe`. The file grows from 1.1 MB to 2.2 MB and needs only what every Windows 10 and 11 has.
- **Added: the IDE opens the files named on its command line.** `CuffScriptIDE.exe program.cuff` opens that file, and so does double-clicking a `.cuff` file once the installer has associated it.
- **Documentation.** The installation guide describes the installer. Building documents how to build the IDE and the installer, and what the installer changes on a machine.
- **Checked, and not checked.** On Windows 11: the whole suite (366 tests) with the statically linked `cuffc.exe`, and `tools/docs.py check`. The installer was built with Inno Setup 7.1 and installed silently for the current user with both tasks. `cuffc`, `cuffsh --version`, the examples, and the IDE opening a file given on its command line all ran. A second install over the first did not add `PATH` twice, and uninstalling left `PATH` and the registry as before. **Not checked:** an install for all users (it needs an administrator prompt), Inno Setup 6, and Windows 10.

---

## v6.5.1 - 2026-12-03

## Description

- **Fixed: a blank line inside a block broke a file with Windows (CRLF) line endings.** In a file saved with CRLF, an empty line inside a function, an `if`, a loop or a class body was read as a line indented to column 0, so the line after it was `E2-001` `unexpected indentation` (or `inconsistent indentation`, if the blank line was in a nested block). A carriage return that ends a line is part of the line ending when the tokenizer looks for blank lines, so an empty line, or one that holds only spaces or tabs, is skipped whatever the line ending, as it already was with LF.
- **Fixed: `tools/docs.py` on Windows in a checkout shared with WSL.** It ran the first of `cuffc` and `cuffc.exe` it found, so with a Linux build beside the Windows one, `check` and `generate` stopped with `WinError 193`. It runs only the build for the platform it is on.
- **Documentation.** The language reference says that a line of only spaces or tabs is blank with either line ending and is not checked against the block's indentation. The duplicated `v6.5.0` heading at the top of the CHANGELOG is removed.
- **Checked.** The whole suite on Windows 11 (MinGW GCC) and on Ubuntu under WSL, and the whole suite again on Windows with every `.cuff` file of the tests and examples converted to CRLF (366 tests). The new syntax tests fail without the fix.

---

## v6.5.0 - 2026-12-03

## Description

- **Security: text is hashed with a per-process key.** Maps, `list_unique` and the CSV library hashed text with `std::hash`, which is the same in every run, so a script, a JSON document or a CSV file could carry many keys that collide and make each lookup walk through all of them. Text is now hashed with SipHash-1-3 keyed with a random number drawn when the process starts. Nothing a program sees changes: a map keeps its keys in the order they were added, and lookups are as fast as before.
- **Security: `DLC:network` cannot be made to send headers or requests of its own.** A URL with a space, a line break or another control character in it is `E4-028` instead of being written into the request line as it was, and a content type for `network_post` with a line break or a control character (a tab aside) is `E4-025`. A redirect's `Location` has such bytes percent-encoded before it is followed, as browsers do. `http://[::1]x/` (something other than a port, path, query or fragment after `]`) is `E4-028`.
- **Security: more addresses are blocked by default.** Besides loopback, private and link-local addresses, the client refuses `100.64.0.0/10`, `192.0.0.0/24`, `198.18.0.0/15`, multicast, reserved and broadcast IPv4 addresses, IPv6 multicast and site-local addresses, and an IPv6 address that carries a blocked IPv4 address in the IPv4-compatible, NAT64 (`64:ff9b::/96`) or 6to4 (`2002::/16`) form, as it already did for `::ffff:a.b.c.d`. `--allow-private-network` lifts all of them. See [the network reference](reference/dlc/network.md#errors).
- **Security: `DLC:filesystem` refuses a path that ends at a link to nothing.** A symbolic link inside the allowed folder whose target did not exist passed the check, and `file_write`, `file_add` or `file_copy` through it created the target wherever it pointed, outside the folder included. Such a path is `E5-008`.
- **Behavior change: `hash_pbkdf2_sha256` counts its limit over the whole key.** Each 32 bytes of the key run the iterations again, so a 1 KiB key with ten million iterations ran 32 times the work the limit was meant to allow, for minutes. The limit of ten million is now on iterations times 32-byte blocks: a 32-byte key may still have ten million iterations, a 64-byte key five million. A call over it is `E4-025` and says how the count was reached.
- **Changed: `hash_pbkdf2_sha256` is about 40% faster**, about as fast as OpenSSL: a round no longer allocates or pads byte by byte (ten million rounds: 10 seconds before, 6 after, on Linux). The results are unchanged (checked against Python's `hashlib`, which uses OpenSSL).
- **Fixed: removing many keys from a large map was quadratic.** `remove` moved every later key; emptying a map of 60,000 keys from the front took 20 seconds and now takes 0.03. The order of the keys, lookups, comparisons, copies and JSON output are as before.
- **Fixed: `list_unique` and the duplicate-header check of `csv_parse_records` were quadratic.** `list_unique` of 40,000 numbers took 4 seconds and now takes 0.01, and a CSV header of 60,000 fields took 5 seconds and now takes 0.06. The results, including the order of `list_unique` and which repeated header is named, are unchanged.
- **Fixed: `input()` read a whole line before checking the string limit**, so a large file with no line breaks piped into a script was held in memory whole. It reads the line a piece at a time and raises `E4-026` once it passes the limit.
- **Fixed: `from_json` produced invalid UTF-8 for half of a surrogate pair.** `"\ud800"` without its other half became the three bytes of the surrogate itself; it now becomes U+FFFD, so every `str` is valid UTF-8.
- **Changed: `index_of` on text** counts characters before the match without copying the text.
- **Fixed: `tools/docs.py` and `tests/coverage.py` on Windows.** `docs.py check` and `generate` failed because the program that asks the engine for its limits was linked without `ws2_32` and `shell32`, and both scripts stopped with `UnicodeEncodeError` on a console whose code page cannot show a character they print (a Korean console and `—`); such a character is now escaped.
- **Documentation.** The network reference lists the blocked ranges and what a URL and a content type may contain; the hash reference and the limits page say how PBKDF2 rounds are counted and how long the most of them take; the filesystem reference and the security policy describe links to nothing and the keyed hash; the language reference says how `input()` meets the string limit; the JSON reference says how a lone surrogate is read. Design notes, section 85, records the reasons.
- **Checked, and not checked.** On Windows 11 with MinGW GCC 16: the whole suite (366 tests), `tools/docs.py check` and `tests/coverage.py`. On Ubuntu under WSL with GCC: the whole suite (366, with the symbolic-link checks Windows skips), the whole suite again with AddressSanitizer and UndefinedBehaviorSanitizer, and 600 generated programs that give the same output from the release and the sanitizer builds, and 600 that give the same output from 6.4.2 and this version. The speed figures above were measured on that Ubuntu against 6.4.2, and PBKDF2 against Python's `hashlib` for several keys, salts, lengths and iteration counts. **Not checked:** macOS, Android, WebAssembly, Clang and MSVC builds, the cuffsh suites, and a real request through a NAT64 or 6to4 network.

---

## v6.4.2 - 2026-11-30

## Description

- **Changed: an error about an argument is drawn under that argument, not under the call.** `add_num(1, "2")` now marks `"2"`
  for `add_num(): parameter 'n2' expects number, got str`, and a library function's `expects argument 2 to be ...` marks its
  argument 2. For a library function written as a method (`text.repeat("x")`) the value before the dot is its argument 1. A wrong
  number of arguments is still drawn under the call. A host function's `Args` checks are drawn the same way.
- **Changed: an index, a slice bound and a map key are drawn under the value in the brackets.** `items[10]` marks `10` for
  `index 10 is out of range`, `items[1.5]` marks `1.5`, `m["b"]` marks `"b"` for a missing key, and `s[2~9]` marks the bound that
  is wrong. So do `items[5] = x` and `remove at 9 from items`. `cannot index into a number value`, which is about what is indexed,
  stays at the `[`.
- **Changed: the value or the name a statement is about.** `with 5`, `fail 42`, a `loop repeat` bound that is not a whole number
  and `remove "x" from items` (not in the list) are drawn under the value. A class name in lower case, a class, function, field or
  method declared twice, and a constant field whose name is not in capitals are drawn under the name instead of `class`, `func`
  or `constant`; `isa Ghost` under `Ghost`.
- **Changed: an error in a pattern literal is drawn at the place in the pattern.** `p"(abc"` marks the `(` that is never closed,
  `p"\d"` the backslash, `p"[one :a|b]"` the space before `:`, `p"[num]5~2"` the `5`, `p"[z-a]"` the range. A pattern built at
  run time with `pattern(text)` is still drawn at the call, since its text is not in the program.
- **Behavior change.** Where an error is reported is also where `err.line` and `err.column` of a caught error point, and the
  column in the headline and in `what()`. A program or a test that compared those numbers for one of the errors above sees the
  new position.
- **Fixed: a combining character.** An error at a combining accent (such as the one in a decomposed `é`) is drawn under the
  letter it sits on, and the marks of a token no longer count such a character as a column.
- **Changed: `cuffc` is 28 KB smaller.** Each node type of the expression tree carried its own copy of the table that finds a
  node's location; there is now one.
- **Checked, and not checked.** On Linux: the whole suite (362 tests) with GCC, Clang, libc++ and two sanitizer builds, and the
  build without libraries (246, 116 left out); ThreadSanitizer on threads, tasks and limits; C++20 and C++23 with GCC, Clang and
  libc++; the cuffsh suites and the PowerShell runners; MinGW builds of `cuffc.exe` and `cuffsh.exe`; s390x under qemu (362);
  Android under qemu (arm64 360, armv7 361: the time zone data and the stack limit the emulator lacks, as before); WebAssembly
  under Node (all 340 it can run). Every error test was run before and after, and each of the 40 whose position moved was
  looked at. Of 1,500 generated programs, the 301 whose output changed differ only in the marks and the column; the release and
  sanitizer builds agree on 500. Instruction counts of the benchmarks move by up to 2% with how the main loop happens to be
  compiled, and the run time is the same. On Windows, the CI workflow run with `act push` passed. **Not checked:** macOS itself and a real Android device.

---

## v6.4.1 - 2026-11-28

## Description
 
- **Fixed: on Windows, `--help` showed the program's path as garbage when it held characters outside the ANSI code page.** `cuffc --help` and `cuffsh --help` printed the path they were started as (the `Usage:` line) from `argv`, which is in the ANSI code page, to a console that shows UTF-8, so a folder such as `C:\Users\...\작업\` came out as `�۾�\�ڵ�` on a Korean Windows. They now print it from the command line as UTF-8, which 6.2.0 already used for every other argument. `cuffsh` switches the console to UTF-8 only once its terminal is set up, which `--help` comes before, so it now does so for as long as the help is printed and puts the code page back afterwards. Other platforms are unchanged.

---

## v6.4.0 - 2026-11-28

## Description

- **Added: `args()`, `exit()`, `assert()` and `print_error()`.** Four built-ins for a script run from a command line, available without `use`: `args()` is the list of arguments the program was given (`cuffc tool.cuff a b` gives `["a", "b"]`), `exit(status)` ends the program at once with a status from 0 to 255, `assert(condition, message)` raises `E7-002` when the condition is false, and `print_error(...)` writes what `print` would to standard error. A program that declares a function of one of these names keeps its own, as before. See [arguments, exit and assert](reference/builtins.md#arguments-exit-and-assert).
- **Added: `E7-002`**, an `assert` whose condition was false. `or_else` catches it, as it catches `fail`.
- **Behavior change: arguments after the script belong to the script.** `cuffc script.cuff a b` refused a second argument ("only one script file may be given", status 2); every argument after the script is now the script's own, even one that looks like an option, and `cuffc`'s own options come before the script. `cuffsh file.cuff a b` does the same for its startup file. A command line that worked before works the same.
- **Added: `exit()` reaches the host.** `Engine::Outcome` has `exited` and `exitStatus`: a run or a call that ended in `exit()` is a success with no report, and the engine can run again. `EngineOptions::arguments` is what `args()` gives. `cuffc` ends with the status, `cuffsh` leaves with it (at the prompt, in its startup file or in a file run with `:load`), and the WebAssembly binding returns `{ success, error, exited, exitStatus }`. No `or_else` stops `exit()`, and tasks still waiting do not finish.
- **Changed: patterns are faster.** Each character test of a pattern is now a table of the bytes it accepts, worked out once when the pattern is compiled, and a pattern that always takes at least one character is only tried where the text has a byte that a match can begin with. `find`, `find_all`, `count`, `split`, `replace` and `replace_all` on a short line: 2.4 times fewer instructions. 5,000 generated patterns and texts give the same results, flags and errors included, as 6.3.0.
- **Changed: library calls are cheaper.** A library function's checks of its arguments are a compare and a branch, with the message built only when one fails, and the machine finds and returns from a library function more directly: a loop that calls `length` twice a pass runs 25% fewer instructions, and `str_upper` in a loop 23% (with an ASCII text changed in place in a copy).
- **Changed: map lookups, `loop each` and JSON.** A `str` that is used as a map key remembers its hash, so a map read again and again with the same key hashes it once (1,000 keys read 100 times: 35% fewer instructions); `loop each` takes each item out of its snapshot directly (28%); `from_json` and `to_json` copy runs of plain characters at once and read whole numbers of up to 15 digits directly.
- **Fixed: in WebAssembly, deep nesting ended in a JavaScript `RangeError`.** A repeated group in a pattern (`(a)+` over about 185 characters under Node 22), an object's `to_str` that shows another object, and a field's default value that makes an object of its own class nested deeper than the JavaScript engine's stack allows, and `cuffRun` threw. The WebAssembly build now counts: a pattern attempt may nest 240 deep and the machine may run inside itself 100 times, and then it raises `E3-103` and `E4-017`, as a native build does. A native build is unchanged.
- **Added: the IDE closes brackets and quotes.** Typing `(`, `[`, `{`, `"` or `'` puts the closing one after the cursor; typing the closing one in front of it steps over it; a selection is put between the pair; Backspace between an empty pair removes both; Enter between brackets puts the closing one on a line of its own. Inside a string or a `note:` comment, and in front of a word, one character is typed as before. The IDE colours the four new built-ins, and its `RUN` and `BYTECODE` commands pass the words after the file to the script's `args()` (after `--`, even ones that start with `-`).
- **Fixed: the shell tests sometimes hung on CI until the job's time limit.** The test harness wrote a 20 KB input to the shell in one blocking write without reading what the shell printed meanwhile; once the pseudo-terminal's output buffer was full, the shell waited for its output to be read and the harness for its input to be read, and the run stopped at the job's 30 minutes with nothing shown. The harness now reads while it writes, a suite still running after `CUFFSH_TEST_HANG` seconds (300 by default, times the wait scale) stops and prints the line it was on, and the workflow's test step has its own 25-minute limit. The shell itself did not change.
- **Fixed: documentation.** `wasm/README.md` said the binding exposes two calls; it has three.
- **Changed: cost.** `cuffc` is 16 KB smaller than in 6.3.0 (1,225,248 to 1,208,872 bytes), with the four built-ins in it: a library function that keeps no state is now held as a plain function pointer instead of a `std::function`, which took code of its own for each of some 300 functions (21 KB of code less). The build without all fourteen libraries that can be left out is 4 KB larger (868,896 to 873,000 bytes): the four built-ins are in every build, and it has few library functions to gain from the pointers.
- **Added: tests.** `control/assert_and_args`, `control/exit_ends_program` and `control/exit_in_task`, eight error cases for the new built-ins, two `cuffc` command-line cases (arguments after the script and `exit()`, arguments after `-`) in `tests/run.sh` and `tests/run.ps1` in place of the one for two scripts (the shell's PowerShell suite likewise, for `cuffsh`), and 10 checks of `exit()` and `args()` through `Engine` in `embedding_test`.
- **Changed: documentation.** The built-ins (a new section, [arguments, exit and assert](reference/builtins.md#arguments-exit-and-assert)), the language reference, the error catalogue, `cuffc` (usage, arguments, exit status) and `cuffsh`, Embedding and the C++ API (`exited`, `exitStatus`, `arguments`), the WebAssembly and npm READMEs, the cookbook (a command-line script), the limits (two internal ones), the known limitations (WebAssembly) and design note 83.
- **Checked, and not checked.** On Linux: the whole suite (362 tests) passes on GCC, on Clang, on Clang with libc++, under GCC AddressSanitizer with UndefinedBehaviorSanitizer and leak detection, and under Clang AddressSanitizer, UndefinedBehaviorSanitizer and the float checks (no report); ThreadSanitizer is clean on the threads, tasks and limits tests; the build without all fourteen libraries passes in its `EXCLUDED_DLC` mode (246 passed, 116 left out); `tests/run.ps1` passes under PowerShell; the shell suites pass (71, 40 and 60 fuzzed sessions, and the PowerShell native checks); the engine, `cuffc`, `cuffsh`, the unit tests and the embedding example compile as C++20 and C++23 with GCC, Clang and libc++; the documentation check passes. 1,500 generated programs give the same output as on 6.3.0 and 500 the same on the sanitizer build; 3,000 mutated programs on the sanitizer build drew no report; 5,000 generated patterns and texts match 6.3.0. Elsewhere: `cuffc.exe` and `cuffsh.exe` build with MinGW-w64 and `-Werror` and the unit tests compile there; on s390x (big-endian, QEMU) the suite passes in full; static Android builds (NDK r27c, API level 29) pass on arm64-v8a 360 of 362 and on armeabi-v7a 361 of 362 under QEMU (the emulator lacks time zone data, and QEMU does not enforce the stack limit); WebAssembly (Emscripten 3.1.6, Node 22) passes every test the binding can run (340, with the 2 that need command-line options skipped), the three that ended in JavaScript's stack limit included. The IDE was driven with simulated keys under Xvfb (24 cases of brackets and quotes, and arguments for `RUN`). **Not checked:** a run on Windows, macOS itself, an Android device, real hardware, and the CI workflows themselves.

---

## v6.3.0 - 2026-11-27

## Description

A release of fixes, speed and portability: no new features.

- **Fixed: the engine did not compile as C++20 or C++23.** It is written in C++17, but a host that includes it may be built with a later standard, and there it stopped with errors: `std::filesystem::u8path` is deprecated there and `path::u8string()` gives a `std::u8string`, and Clang instantiated the destructors of the syntax tree's parts before the tree's `Expr` was complete. The engine, `cuffc`, `cuffsh`, the unit tests and the embedding example now compile warning-free as C++17, C++20 and C++23 with GCC and Clang (and with libc++), and a CI step compiles `cuffc` and the embedding example as C++20 and C++23 on every change. Paths made from UTF-8 text, and turned back into it, go through `pathOfUtf8` and `utf8OfPath` (`engine/common/PathSandbox.h`), the same under every standard.
- **Behavior change: an HTTP response whose status is not three digits is refused.** `DLC:network` read the status with `atoi`, so `HTTP/1.1 abc` was status 0 and a status too long for an integer was undefined behaviour. Such a response is now "malformed status line from server" (`E4-028`), as other malformed responses are; a status of three digits is read as before.
- **Changed: building text at the top level and in a field is faster.** 6.2.0 added to a text in place only for a variable inside a function. A top-level variable (`s = s + more` in the main program, or in a function after `global s`) and a field (`self.text = self.text + more`) copied the whole text on every pass, and most programs that build text do it at the top level. They are now added to in place too: 20,000 pieces at the top level run 36 times fewer instructions, in a field 21 times. A field is added to only when the write cannot fail, so a constant field, a private one or one of another type still ends in its error with the text as it was; any other holder of the text keeps what it had.
- **Changed: maps with more than 8 keys are faster.** Each new key was hashed for the search, again for its place in the table, and again every time the table grew; the table now keeps each key's hash, and a search compares it before the text. Storing 50,000 keys and adding 100,000 items to a list runs 11% fewer instructions. A map of 8 keys or fewer is as it was.
- **Changed: cost.** `cuffc` has the same size as 6.2.0 (1,225,248 bytes; its code is 2.4 KB larger, inside the same pages). The build without all fourteen libraries is 8 KB larger (860,704 to 868,896 bytes), the same 2.4 KB crossing two page boundaries.
- **Fixed: the shell tests sometimes hung on CI until the job's time limit.** The test harness wrote a 20 KB input to the shell in one blocking write without reading what the shell printed meanwhile; once the pseudo-terminal's output buffer was full, the shell waited for its output to be read and the harness for its input to be read. On macOS, whose buffers are small, this happened on some runs, which then stopped at the job's 30 minutes with nothing shown. The harness now reads while it writes, a suite still running after `CUFFSH_TEST_HANG` seconds (300 by default, times the wait scale) stops and prints the line it was on, and the workflow's test step has its own 25-minute limit. The shell itself did not change.
- **Fixed: documentation.** `known-limitations.md` said that a field's declared type is checked on its default value only; every later assignment is checked too (`E4-020`), as the class reference says. `hw_beep` was written `hw_beep(hertz, seconds)` though both are optional (now `hw_beep([hertz [, seconds]])`, and the page says what only `hertz` gives); `math_min` and `math_max` were written with two arguments though they take one or more. Building's table of what each library adds to `cuffc` is measured again. How it works, Building, Embedding, Code style and CI describe the text, the C++ standards and the new CI step; design note 82 records the release. Every signature in the library pages was checked against the engine's argument counts, every `cuff` block that the documentation check does not run was parsed, the claims of Known limitations were tried, and the C++ API reference was compared with the headers.
- **Added: tests.** `text/str_append` covers a top-level variable and a field (with the other holders, a constant field, a private field and a subclass), `collections/map_many_keys` a map that crosses 8 keys both ways, is copied, and comes from a literal and from JSON, `limits_test` a top-level text added to in place that goes past the string limit (the error leaves it as it was), and `dlc_guards_test` status lines of two, three and four digits, of letters and of twenty digits. The suite is 350 tests.
- **Checked, and not checked.** On Linux: the whole suite (350 tests) passes on GCC and Clang, on Clang with libc++, and under AddressSanitizer with UndefinedBehaviorSanitizer; ThreadSanitizer is clean on the threads and tasks tests; the build without all fourteen libraries passes in its `EXCLUDED_DLC` mode (235 passed, 115 left out); the shell suites and both PowerShell runners (under PowerShell on Linux) pass; the documentation check passes. 1,500 random programs give the same result on the release and the sanitizer build, and 3,000 mutated examples and tests cause no crash, hang or sanitizer report. 6,036 numbers, printed, put in an f-string and given to `to_str`, read as they did in 5.1.0. On a big-endian machine (s390x, under QEMU) the suite passes but for the test of a lower stack limit, which the emulation does not apply; the hashes match their test vectors. Android arm64-v8a and armv7a builds pass under QEMU but for the time zone data and the stack limit that the emulation lacks, as in 6.2.0; the WebAssembly build passes under Node but for the three cases that reach the JavaScript stack, which Known limitations lists. `cuffc.exe` builds with MinGW-w64 and `-Werror`, and it and `cuffsh.exe` compile with MinGW-w64 as C++17 and C++20. Not checked: a run on Windows, macOS or a real Android device, and CI itself.

---

## v6.2.0 - 2026-11-24

## Description

- **Added: backtraces.** An error inside a function now says which calls led to it, outermost last, under its report: `in divide, called from:` and then `line 5 in average: return divide(total, count)`, `line 9: print(average([]))`. A method is `Class.method`, a function of a module is shown with its file, a function that calls itself is one line with the number of times, and after the first 30 calls only the last 10 are kept with the number left out between them. An error at the top level is reported as before. An error from a task goes on from the `await` that received it, and one raised again with `fail err` keeps the calls it first came out of and goes on from the `fail`. A handler sees the same in the new field `err.backtrace`: a list of maps, innermost first, with `function`, `file`, `line`, `column` and `repeated`. For C++, `CuffError::traceEntries()` and `formatTrace` in `engine/common/ErrorFormat.h`. Design note 81.
- **Behavior change: `Error` has a field `backtrace`.** A class that extends `Error` and declares a field of that name itself is now `E4-037`, as for the other fields of `Error`. A report of an error inside a function is longer by the backtrace; one at the top level is unchanged. Catching an error costs a little more, because the handler's `Error` gets its backtrace: a loop that does nothing but catch 40,000 errors runs 13% more instructions; a program that does not fail runs as before.
- **Added: builds without some libraries.** `make EXCLUDE_DLC="network hardware"` leaves those libraries out of the binary, and so do `mingw32-make -f Makefile.win`, `make wasm`, `cli/build.sh` and `cli\build.bat` (with `EXCLUDE_DLC` set), `android/build.sh EXCLUDE_DLC=...`, CMake's `-DCUFF_EXCLUDE_DLC="network;hardware"`, and `-DCUFF_EXCLUDE_DLC_<NAME>` in a host's own build. A library left out is unknown to that binary exactly as a name that never existed: `use DLC:network` is `E5-004`, with the libraries that are there in its hint; its methods are not methods ("has no method"); the flags that only it reads (`--no-network`, `--allow-private-network`, `--no-filesystem`, `--hardware`) are unknown options and are not in `--help`. Its code is not in the binary: without all fourteen that can be left out, `cuffc` is 860,704 bytes instead of 1,225,248. `DLC:convert` cannot be left out (its functions are built-ins), and a name that is not one of the fourteen stops the build. `Engine::Options` keeps every field in every build, so a host compiles against either. The documentation describes the full build; [Building](contributing/building.md#leaving-libraries-out) has what each library costs. `CUFF_DISABLE_NETWORK` keeps its meaning (the library loads; its functions report that the feature is unavailable).
- **Added: testing a reduced build.** `EXCLUDED_DLC="network hardware" tests/run.sh` counts a test that stops at a library that is not there as left out, requires every other test to pass exactly as in the full build, and first checks that the binary really is without them. The names that can be left out are listed once, in `engine/dlc/libraries.txt`, which every build file reads (the makefiles include it; CMake, `cli/build.sh`, `cli\build.bat`, `tests/run.sh` and CI read its `DLC_NAMES` line). `tools/docs.py check` keeps that list equal to the engine's table, fails when a build file keeps a list of its own, and keeps the three makefiles' conversion of a name to the macro's upper case the same. CI builds and tests `cuffc` without every library that can be left out, and the shell and the Windows builds without two.
- **Fixed: on Windows, folders outside the ANSI code page.** The engine read the paths a host hands it (`scriptDir`, `rootDir`) in the ANSI code page, so a folder whose name the code page cannot write (Korean on a Windows set to English, say) could not be given at all. They are now UTF-8, like every other string of the engine; a string that is not valid UTF-8 is still read in the ANSI code page, so a host that passes ANSI paths keeps working. `cuffsh`, which has its paths in UTF-8, handed such a folder over as "." (converting it threw, and the fallback was the current folder), so a module beside a startup file in a Korean-named folder was not found; it now hands the folder over as it is.
- **Fixed: `cuffc` on Windows with names and text outside the ANSI code page.** It took its command line from `argv`, which is in the ANSI code page, and opened the script through it, so a script whose name or folder held other characters could not be opened. It now reads the command line as UTF-16 and the file through the wide API, as `cuffsh` does. On a console it also writes UTF-8 and reads the keyboard as UTF-8 while it runs (`print("한글")` was garbled on a console set to code page 949 or 437, and `input()` returned text in the console's code page), and puts the console's code page back when it ends, also after Ctrl+C; output to a pipe or a file is unchanged. `Makefile.win` links `shell32` for `CommandLineToArgvW`.
- **Fixed: `cuffc` ran a folder as an empty program.** Given a folder instead of a script, it opened it as a stream with nothing in it and ended with status 0, on Linux and macOS. It is now `Error: Cannot open file '<name>'` with status 1, as for a file that is not there. A pipe (`cuffc <(...)`, `/dev/stdin`) is read as before.
- **Changed: `cuffc` is built from the engine alone.** On Windows it used the shell's console and command-line code (`cli/Terminal.h`, `cli/Platform.h`), so it could not be built without `cli/`. That code is now in `main.cpp`, which takes the rest from the engine (`hostPath` for the script's name, `<windows.h>` as the engine includes it); `main.cpp` and `engine/` build on their own on every platform. `tools/docs.py check` fails when a file in `engine/`, `main.cpp` or `wasm/` includes one from `cli/` or `ide/`.
- **Changed: building text is faster.** `t = t + more` adds to the text in place when `t` is the only value that holds it, so a loop that builds a string piece by piece no longer copies the whole string on every pass (20,000 pieces: 80 times fewer instructions); any other holder of the text keeps what it had. A number, boolean or `empty` in an f-string is written into the result directly instead of being made a `str` first, a number's text is made without a call to `floor` and two digits at a time, and `print` writes each line at once. Counted in instructions: 1.43x fewer on a program that only builds f-strings, 1.36x on one that prints numbers, 1.27x on the text benchmark, 1.99x on the collections benchmark, and no change (within 0.01%) on `fib24`, `calls`, `objects` and `fields`. The text a program writes is the same: 6.2 million numbers were compared with the 6.0.0 code, and the fuzzer's programs give the same output.
- **Changed: cost.** `cuffc` is 16 KB larger than in 6.1.0 (1,208,864 to 1,225,248 bytes), nearly all of it for backtraces (12.7 KB of code). The speed of a program that does not fail is unchanged, apart from the faster text above.
- **Changed: two hints in a reduced build.** "has no method" and "must be a whole number" named `str_upper` and `DLC:math`'s rounding; a build without those libraries gives the advice without the name.
- **Added: Android in CI.** A job builds `android/` with the runner's NDK for the four ABIs, and once for arm64-v8a without two libraries; a runner with no NDK, such as a local `act` image, skips it with a note. The platform table in [Building](contributing/building.md#platforms) lists Android.
- **Fixed: documentation.** `known-limitations.md` said that paths given to the engine are in the ANSI code page on Windows; it now says what is so.
- **Added: tests.** `errors/backtrace` (`Error.backtrace` through a method, a module, recursion, a task and an error raised again), 6 checks of the report's backtrace in `error_snippet_test`, `text/str_append` (what in-place adding must not change) and `text/fstring_values`; the Windows shell suite checks a module beside a script in a Korean-named folder, for `cuffsh` and `cuffc`. A new section of `tests/run.sh` and `tests/run.ps1`, `cuffc command line`, checks a folder, a missing file, a name with Korean and a space, `--`, the script from standard input, an unknown option and two scripts. The suite is 349 tests (339 in 6.1.0), and the 235 examples of the documentation pass.
- **Changed: documentation.** Building (leaving libraries out, with each library's cost; Android), Installation, Errors and debugging (backtraces), the `Error` fields in the language and class references, the glossary, the error model and the C++ API, Testing (a reduced build; Android without a device, under QEMU), CI, Extending (adding a library to the build lists), Embedding and `cuffc` (paths and text on Windows), How it works (texts and sharing), Known limitations, the README, `android/README.md`, `cli/README.md`, and design notes 80 and 81.
- **Checked, and not checked.** On the final code, on Linux: the whole suite (342 tests) passes on GCC and Clang, on Clang with libc++ (the standard library of macOS), under GCC AddressSanitizer with UndefinedBehaviorSanitizer and leak detection, under Clang AddressSanitizer, UndefinedBehaviorSanitizer and the float checks (no report), on the `switch` form of the machine and on the cycle-stress build; ThreadSanitizer is clean on the threads test; the build without all fourteen libraries that can be left out passes in its `EXCLUDED_DLC` mode; the shell suites, both PowerShell runners (under PowerShell on Linux) and the documentation check pass. Fuzzing: of 1,500 generated programs, the 357 whose output differs from the code before backtraces differ only by the backtrace added to an error report; 500 and 400 give the same output on the `switch` and sanitizer builds; 3,000 mutated programs on the sanitizer build and every library function and method called 300 times with edge-case arguments drew no report (one call, `time_sleep(255)`, ran past the harness's own 20-second limit, as in 6.0.0). Before backtraces were added, on the same tree otherwise: each of the fourteen libraries left out alone (no test failed), `_GLIBCXX_DEBUG`, the dynamic-names build, the `CUFF_DISABLE_NETWORK` build (only the four tests of the client fail, as before), ThreadSanitizer on the limits and tasks tests, and the Android builds: NDK r27c builds the four ABIs without a warning, and static builds run the suite under QEMU on armeabi-v7a (340 of 341). On the final code, the static arm64-v8a build passes 340 of 342 under QEMU (the emulator lacks time zone data, and one test runs past its 10-second limit under emulation), and the other ABIs compile with `-Werror`. WebAssembly (Emscripten 3.1.6, Node 22): everything but the three tests that end in JavaScript's stack limit (known limitations). After `cuffc` stopped using `cli/`: the suite (349 tests) passes on GCC, on Clang, under AddressSanitizer with UndefinedBehaviorSanitizer, in the build without all fourteen libraries (236 pass, 113 left out) and under both PowerShell runners; the shell suites pass; `cuffc.exe` builds from `Makefile.win` with `-Werror`, also with `cli/` and `ide/` removed; `cuffc` is the same size as before. **Not checked:** a run on Windows (`cuffc.exe`, `cuffsh.exe`, the 13 unit tests and the reduced builds compile with MinGW-w64 and `-Werror`, but Wine does not run here, so the Windows console code and the new Windows shell checks have run only on Linux), macOS itself, an Android device, real hardware, and the CI workflows themselves.

---

## v6.1.0 - 2026-11-21

## Description

- **Added: bit operations in [`DLC:math`](reference/dlc/math.md#bits-and-bases).** `math_bit_and`, `math_bit_or` and `math_bit_xor` (two or more numbers), `math_bit_not(x, width)`, `math_bit_shl` and `math_bit_shr`, and `math_bit_test(x, position)`, on the whole numbers from 0 to 2^53 - 1 that a `number` holds exactly. A negative number, a fraction, a larger number, and a left shift that would push a bit past the 53rd are `E4-025`, so no bit is lost silently, and `math_bit_not` is given the width to take the complement in, as a number has none of its own. They are functions, not operators: the grammar and the loop are unchanged.
- **Added: `math_to_base(x, base [, width])` and `math_from_base(text, base)`** in `DLC:math`. The language has no hexadecimal or binary literals, so these write a number's digits in a base from 2 to 36 (lowercase, padded with zeros to `width`) and read them back (only digits: no sign, `0x` or spaces; `E4-025` otherwise).
- **Added: methods.** All nine are also methods: `12.bit_and(10)`, `255.to_base(16)`, and `"ff".from_base(16)` on a string.
- **Changed: cost.** `cuffc` is 8.5 KB larger (1,200,384 to 1,208,864 bytes). The nine functions are registered from one table of function pointers, as `DLC:hardware` is; one lambda each made it 16.7 KB larger. The loop is not touched.
- **Changed: the IDE** colours the new function names (`ide/ide.py`), and the documentation check still keeps its lists the same as the engine's.
- **Fixed: documentation.** `known-limitations.md` said that there are no bitwise operations; it now says what there is and what there is not.
- **Added: tests.** `libraries/math_bits` and 10 error cases (`bits_*`, `base_*`). The suite is 339 tests, from 328, and the 235 examples of the documentation pass. The new tests were also run under GCC's AddressSanitizer and UndefinedBehaviorSanitizer. Not run again for this version: the Clang sanitizers, the stress and dynamic builds, the fuzzers against 5.2.0 and the out-of-memory sweep, which were run for 6.0.0 on the code without these functions.
- **Changed: documentation.** The math page (bits and bases, with two examples), the function index, the library table, the README, and design note 79.

---

## v6.0.0 - 2026-11-20

## Description

- **Behavior change: an `async` call that is not awaited is a task.** `f()` on an `async` function starts a task and gives a `Task` value at once; `await t` waits for that task and gives its result, `t.done()` (or `task_done(t)`) tells whether it has finished. A task runs when the code that is running waits, and while one task waits the others run, so waits overlap: three requests answered after 300, 200 and 100 ms take 0.38 s together, and 100 requests of 50 ms take 0.22 s. One thing still runs at a time and nothing is interrupted; there are no threads. `await f()` of a call is unchanged, and a program that never waits prints in the same order as before: its tasks run after its last line, in the order they were started. What changes: such a call gives a `Task` where it gave `empty`; a module's top level no longer runs its tasks when it ends (they belong to the program, and run when it waits); and an error in a task is no longer lost. It is raised at each `await` of the task, where `or_else` can catch it, and it ends the program when the task was started by a call written on its own line, or when its `Task` is never awaited. `Task` is a built-in class: `Task()`, `class Task` and `extends Task` are errors (`E4-034`, `E4-038`, `E4-032`). [Tasks](reference/language.md#65-asynchronous-functions-and-tasks), [how they run](internals/how-it-works.md#tasks), design notes item 71.
- **Added: `time_sleep(seconds)`** in `DLC:time`. It waits without holding the other tasks up. A negative number, or one above the sleep limit (1000 days), is `E4-025`.
- **Changed: `DLC:network` requests wait the way tasks do.** A request made in a task lets the others run until its answer comes; at most 32 are under way at once and the rest wait their turn. The HTTP client is a state machine over non-blocking sockets (one implementation, also for a request made outside a task). A program with `--timeout` is ended when the limit is reached, also in the middle of a request or a sleep. A body longer than its `Content-Length` is cut to that length, and the limits on the length of a status line, a header line and a chunk-size line are exact. The name lookup still holds everything up until the system answers.
- **Added: `E4-043`**, raised where the program waits when every task waits for another and none can go on, and when a task awaits itself.
- **Added: the C++ API is one class, `cuff::Engine`.** Besides `run`, `execute` and `reset`, a host can call a function of the program (`call`, with arguments checked as a script's call is, and default values), read and set its top-level variables (`get`, `set`, which respects declared types and constants), and give it functions of its own (`addFunction` with `Args`, whose readers check the arguments as a library function does; `Args::fail` and a `std::exception` are `E4-042`, which a script can catch). Values cross as `cuff::Value`. A host function that calls the engine that is running it gets `E4-016`. `Session` and `CuffEngine` remain as names for `Engine`; `CuffEngine::run(source)`, which only parsed, is `Engine::parse`, and `debugDump` is `Engine::dump`. [C++ API](reference/cpp-api.md), [embedding](guide/embedding.md), design notes item 72.
- **Added: three libraries.** [`DLC:csv`](reference/dlc/csv.md) reads and writes comma-separated text (RFC 4180: quotes, line breaks in quotes, CRLF, a byte order mark), as rows or as records keyed by the first row, with any one-character separator; every field read is a `str`. [`DLC:hash`](reference/dlc/hash.md) has SHA-256, SHA-512, SHA-1, MD5 and CRC-32, HMAC-SHA-256 and HMAC-SHA-512, PBKDF2-HMAC-SHA-256, a comparison in constant time (`hash_equal`), Hex, Base64 and URL-safe Base64, and conversions between a `str` and a list of bytes; it takes bytes as a `str` or a list of numbers, and is checked against the published test vectors and, on 592 random inputs, against Python's `hashlib`. [`DLC:path`](reference/dlc/path.md) joins, splits and normalizes paths as text, with `/` as the separator, and gives the base name, folder, extension, stem and relative path, the same on every machine. All three are written without a dependency. New limits: the rounds and the key length of PBKDF2. Design notes item 77.
- **Added: `DLC:hardware`.** [`DLC:hardware`](reference/dlc/hardware.md) gives a program the parts of the device it runs on: `hw_battery`, `hw_button`, `hw_led`, `hw_beep`, `hw_screen_text`, `hw_serial`, `hw_sensor`, `hw_pin`, `hw_pwm` and `hw_analog`, and `hw_supports` to ask first. The engine reaches no hardware itself: the host gives each part as a function of its own (`Engine::Options::hardware`, a `cuff::Hardware`; see [Giving a program hardware](guide/embedding.md#giving-a-program-hardware)), and a part it does not give is the new **`E4-044`**, so hardware is off until a host turns a part on and one program runs on a device with the part and on one without. Arguments are checked before the host is called, and what the host gives back is checked as well (`E4-042`). `cuffc --hardware` and `cuffsh --hardware` give what a desktop or laptop computer has without a library: the battery and the temperature on Linux, the battery on Windows, and a beep. No syntax changes and no dependency. Design notes item 78.
- **Added: `cuffBytecode(source, scriptDir)` in the WebAssembly build** (and in the npm package's types): it runs the script and prints each piece of bytecode as it is compiled, as `cuffc --bytecode` does, beside `cuffDump`, which prints the tokens and the syntax tree.
- **Added: the desktop IDE** (`ide/ide.py`, built into one program with PyInstaller from `ide/CuffScriptIDE.spec` and `ide/requirements-build.txt`). It colours every built-in and library function of 6.0.0 and numbers with an exponent, and knows `--hardware`; `tools/docs.py check` now fails when its lists of functions differ from the engine's.
- **Added: exponents in number literals:** `1e6`, `2.5E-3`, `4e+2`.
- **Changed: a letter touching a number is `E1-003`, with the reason:** `2x`, `1e`, `0x10`, `1_000`. They were `E2-001` with a message about the next token (`expected ')' ... (got 'x10')`), because the number ended at the letter.
- **Behavior change: two functions of one name at the top level of one file are `E2-010`.** The second one silently replaced the first, also above it. A module may still bring in one of a name the program has. Rename or remove one of the two. (`phenomena/last_declaration_wins` is now `phenomena/own_function_replaces_library`.)
- **Behavior change: the texts one engine runs are one program.** The entries of `cuffsh` and the pieces a host gives `Engine::run` may no longer declare again a function, a class or a top-level variable that an earlier one declared: that is `E2-010` (`E4-038` for a class), as further down one file, where the later declaration used to replace the earlier one. Nothing of such a text runs, and a text whose functions and classes cannot all be declared leaves none of them behind. A variable whose declaration never ran (its text failed first) may be declared later. Give the variable a new value (`x = ...`), choose another name, or start again (`:reset`, `Engine::reset()`). The shell has no rule of its own any more. Design notes item 78.
- **Changed: `length`, `contains` and `index_of` are built in.** They needed `use DLC:string`, `DLC:list` or `DLC:map`. Programs that load those libraries are unchanged; a function of the program with one of these names still replaces it.
- **Changed: an empty body may be written on one line for every block** (`func later() do: end`, `if ready do: else do: print("no") end`); only a class allowed it.
- **Changed: the reserved-word hint** names any keyword written where a declaration has its name (`number if = 1`).
- **Added: cycles are freed.** Lists, maps and objects that refer to each other (a list that contains itself, two objects that hold each other) were kept until the process ended. Each engine now keeps a record of those it made and looks, every so often, for groups that nothing outside them refers to, and frees them; whatever the program, a task or the host still holds is kept. A program that makes 200,000 pairs of objects that hold each other ran in 98.7 MB and runs in 9.0 MB. `Engine::collectCycles()` does it at once, and the option `collectCycles` switches the search off. A cycle that passes through a task (an object that keeps the `Task` whose result is that object) is freed too; one the host still holds when its engine is destroyed is not. [Memory](internals/how-it-works.md#memory), design notes item 74.
- **Changed: memory.** A map keeps its keys once, beside a table of positions, and none for eight keys or fewer: 200,000 entries take 23.5 MB, from 34.5 MB. A string's record is 48 bytes, from 64: 300,000 short strings take 38.6 MB, from 43.1 MB. 300,000 small objects take 63.6 MB, from 78.6 MB. A task's stack starts at about 1.4 KiB, so 9,000 sleeping tasks take 23 MB.
- **Fixed: running out of memory could end the process.** Writing the report of `E6-003` needed memory too, and failing there ended the process; it is written from memory set aside for it, and the engine can be used again. Taking a deeply nested value apart no longer needs memory either. A failure to make the `Error` value that an `or_else` receives left the frames it passed in place, and their use afterwards read memory that had gone; they are unwound. An allocation was made to fail at every ninth point of every test program (25,018 runs) and at every point of the library tests, with no crash. One case is outside the engine: GCC's library for reading folders ends the process when it runs out of memory, which `file_list` cannot prevent.
- **Changed: cost.** Counted in instructions against 5.2.0: lists, maps and f-strings 9.2% fewer, field reads, stores and method calls 3.0%, calls 2.4%, text 2.3%, loops 1.3%, recursion 0.5%, making objects 0.3%; a function that makes a list in every call 5.6% more (the record of values for the cycle search), and start-up 2.0% more. The stripped `cuffc` is 1,200 KB, from 1,008 KB (19.1% larger: 6.5% for the tasks, the new HTTP client and the cycle search, 12.6% for the four new libraries and what `--hardware` gives), and the engine source 979 KB, from 794 KB.
- **Changed: the engine is 49 headers, from 77** (44 before the four new libraries and `DesktopHardware.h`). Headers that were only ever included together are merged (the tokenizer's scanners into `lexer/Tokenizer.h`, the keyword table and colon check into `lexer/Lexer.h`, the statement parsers and `parseProgram` into `parser/Parser.h`, the literal parser into `ExpressionParser.h`, the text helpers into `common/Text.h`, `ProgramError` into `Interpreter.h`); each library is still a header of its own. `engine/Session.h`, `engine/ParseProgram.h` and the folder `engine/tokenizer/` are removed: include `engine/CuffEngine.h`. The merge changed no instruction.
- **Added: tests.** `functions/tasks_basic`, `tasks_waiting`, `tasks_errors`, `classes/tasks_in_classes`, `modules/tasks_and_modules`, `values/number_exponent`, `syntax/empty_one_line_bodies`, `phenomena/own_function_replaces_library`; error cases for deadlocks, a task awaiting itself, a task's error that nothing receives, `await` of a value that is not a task, `task_done` of a wrong value, `time_sleep` of a negative number, the waiting-task limit, `await` without an operand, a function declared twice, numbers that a letter touches, a too large exponent, `extends Task`, and a keyword as a declared name; unit tests `embedding_test.cpp` (67 checks: calls, variables, host functions, re-entry, cycles, cycles through tasks) and `tasks_test.cpp` (23 checks: budgets while waiting, an engine used after tasks failed, host calls with tasks, 40 overlapping requests); shell tests that a later entry cannot declare a function again, and unit tests that a later run cannot declare a class or a variable again; `libraries/dlc_csv`, `dlc_hash`, `dlc_path`, `dlc_hardware` and 17 error cases for them; `hardware_test.cpp` (56 checks: what reaches the host and comes back, a host that gives nothing or one direction of a part, what `--hardware` reads from a `/sys` of the test's own). The `Sanitizers` workflow runs with leak detection on, and once more on a build that looks for cycles at nearly every step (`-DCUFF_CYCLE_STRESS`).
- **Changed: documentation.** The language reference (tasks, numbers, built-ins), the grammar, the classes reference, the errors (with `E4-042`, `E4-043` and `E4-044`), the built-ins, `DLC:time` and the string, list and map pages, the C++ API and the embedding guide (rewritten for `Engine`), known limitations, the glossary, the FAQ, the language tour, phenomena, and the internals pages (architecture, source map, how it works, the bytecode machine, the error model, resource limits) describe 6.0.0; design notes 71 to 78 record the decisions, the four new libraries have pages of their own, the embedding guide has a section on giving a program hardware, and `SECURITY.md` one on `DLC:hardware`. `examples/09_async.cuff` shows tasks. Proposals that were considered and not made are listed in design note 73.
- **Checked, and not checked.** GCC and Clang on Linux with `-Wall -Wextra -Werror`, and the build without `DLC:network` (where only the four tests that expect a network error differ); the whole suite (328 tests) on GCC and on Clang, on the builds with a `switch` loop and with the dynamic machine, under AddressSanitizer and UndefinedBehaviorSanitizer with leak detection on (once more on a build that looks for cycles at nearly every step), under Clang's sanitizers with its float checks, and with checked containers (`-D_GLIBCXX_DEBUG`); the threads, limits, tasks and embedding tests under ThreadSanitizer, with no warning; every library function and method called 400 times with edge-case arguments under the Clang sanitizers, the `hw_` functions once more with `--hardware`, and 3,000 mutated programs, with no problem; 1,200 generated programs and 800 generated shell sessions against 5.2.0, where every difference is one this entry lists (`length` built in, a `Task` where `empty` was, a later entry that declares a name again), and 2,000 programs and 2,600 sessions against the dynamic machine, the `switch` loop and the sanitizers, with no difference; running out of memory at every ninth allocation of every test program (25,018 runs) and at every allocation of the library tests, every run ending in a report; the hashes against the published test vectors and 592 random comparisons with Python's `hashlib` and `hmac`, `DLC:csv` against Python's `csv` on 200 random tables, `DLC:path` against `posixpath` on 255 paths; what `--hardware` reads, against a `/sys` of the test's own; the network client against local servers; `tests/run.ps1` and the shell tests under PowerShell 7 on Linux; the 233 examples of the documentation; the WebAssembly build (Emscripten 3.1.6, Node 22) on every example and test, where the three programs that [known limitations](reference/known-limitations.md) names still overflow the JavaScript stack at its default size and end as on Linux with a larger one. The MinGW-w64 build of `cuffc` and of all 13 unit tests compiles with `-Werror`, and so do the Windows and macOS parts of `--hardware`, but none was run: the Wine at hand could not start any program. Not checked: Windows itself, macOS, a browser, musl, Android, IPv6 against a live server, and real hardware (a laptop's battery and temperature, the parts of a board).

---

## v5.2.0 - 2026-11-13

## Description

- **Changed: the engine runs bytecode.** Each function, and each statement of the top level, is compiled into instructions for a register machine the first time it is needed, and the machine runs them; the syntax tree is no longer walked. The language is what it was: the order in which things happen, every error and its text, and the number of steps every program takes are unchanged, and the two engines were run side by side on every example and test and on about 110,000 generated programs to hold that (design notes, items 67 and 69). `engine/bytecode/` holds the instruction set and the compiler, `engine/interpreter/Interpreter.h` is the machine, and `docs/internals/bytecode.md` describes both.
- **Changed: cost.** Counted in instructions against 5.1.0, a program runs this many times fewer: recursion (`fib(30)`) 4.9, calls with a default parameter 4.4, loops in a function 6.5, the same loops at the top level 3.9, field reads, stores and method calls 4.0, making objects 2.9, lists, maps and f-strings 1.8, a program that mostly calls library functions 1.2. A statement that runs once costs about what it did, because compiling it takes what running it saves. Wall-clock times follow (`fib(30)` 246 ms to 47 ms on the development machine). A program at the call depth limit peaks at 5.5 MB of memory where it peaked at 7.4 MB. The price is size: the stripped `cuffc` is 1,008 KB where it was 881 KB (14.4% larger) and the engine source 796 KB where it was 613 KB.
- **Changed: start-up is 7% cheaper** (2.76 M instructions for `print("hello")`, from 2.98 M). The parser and the interpreter measure the thread's stack before every parse and every run, and with glibc and Bionic the first thread's answer comes from reading `/proc/self/maps`, about 125,000 instructions each time. The answer is now kept for each thread for as long as the stack limit (`RLIMIT_STACK`) is the same; other C libraries are still asked every time. Together with the machine, this makes every example and test case of 5.1.0 cheaper to run once, by 7% in all (296 M instructions for the 87 programs, from 317 M), and `cuffsh`, which parses and runs every entry, no longer pays it for each one.
- **Behavior change: recursion ends at the call depth limit and nowhere else.** A call takes a frame of the machine and no native stack, so a function with a large body recurses exactly as deep as a small one, on every platform. A program that recursed deeply through large functions and stopped with `E4-017` ("native stack budget exhausted") before the call depth limit now runs on to that limit; no program that ran fails. The stack budget (`stackBudgetBytes`) now bounds only what nests inside the engine: an object's `to_str` that shows another object, a field's default value that makes another object, a module that loads a module. A default value that makes an object of its own class is the plain case, and still ends in `E4-017`. `limits::kPlainCallStackBytes` is replaced by `limits::kNestedCallStackBytes`.
- **Behavior change: `loop each` checks the type of its variable for a map's keys and a text's characters.** The language reference has always said that the type is checked against every element; the engine did it for a list only, so `loop each number key in some_map` ran with a str in `key`. It is `E4-020` now. A program this stops declared the wrong type: write `str` or `any`.
- **Fixed: the `dlc_filesystem_folders` test, which failed on Windows and macOS.** The test wrote `b.txt` and `B.txt` into one folder, and on a file system that ignores case those are one file; the library did what the file system told it. The test now uses names that differ by more than case (`Zulu.txt` sorts before `alpha.txt`, which still shows the byte order), and the `DLC:filesystem` page says what depends on the file system. Running the Windows build under Wine reproduces the three lines of the failure with the old test and passes with the new one.
- **Fixed: an error in a function from another file is drawn from that file in every case.** In a parameter's default value, for `stop`, `skip` or `return` outside a loop or function, in a field's default value, and inside a `to_str` that `print` ran, the report had the right line and column and showed the text of the file that made the call. The same held for a function from an earlier entry in `cuffsh`.
- **Fixed: the locale of the host process changed what a script means.** A program that hosts the engine and calls `setlocale` (many toolkits do) made the C library read and write numbers with its own decimal point: under a German locale `1.5` in a script was read as `1`, so `1.5 is 1` was `true`, `to_number("2.75")` and `from_json` lost their fractions, and `0.25` printed as `0,25`. Under a Turkish locale `str_upper("istanbul")` gave `iSTANBUL`. Numbers are now read and written with `.` and letter case is ASCII whatever the locale (`engine/common/NumberText.h`, `Ascii.h`), at no cost where the locale already writes `.`.
- **Fixed: `DLC:network` ended a process that had more than 1,024 files open.** The client waited for its socket with `select()`, which cannot watch a descriptor numbered 1,024 or more: with glibc's checks the process aborted, without them the stack was overwritten. It waits with `poll()` on POSIX systems. Every wait now also ends at the request's deadline, so a server that goes quiet near the end can no longer stretch the 15-second limit to almost twice that.
- **Fixed: addresses and redirects in `DLC:network`.** A relative `Location` is resolved against the address that was requested, as RFC 3986 says (`c` from `/a/b` is `/a/c`, `../c` goes up); it was resolved against the root of the host, and `..` was sent as it was. A query right after the host or port (`http://host?x=1`, `http://host:8080?x=1`) is no longer taken as part of it, a `#fragment` is not sent, and an IPv6 host goes into the `Host` header in brackets. A chunk size or `Content-Length` that is not a number is a malformed response (`E4-028`); it was read as `0`, which cut the body short without an error.
- **Fixed: a repeat of one character in a pattern stopped at about 1,500 characters.** `[any]*`, `[num]+`, `x3~` and the like nested once inside the matcher for every character they took, so a run longer than that ended in `E3-103`, even for `text matches p"[any]*"`. Such a repeat is now a scan, and runs as far as the text goes; what every pattern matches is unchanged. A scan does not spend the step budget, so a pattern that ran out of steps (`E3-101`) may now finish. A repeated group still nests, and stops at a few hundred rounds (`phenomena.md`).
- **Fixed: size checks that could wrap round on 32-bit platforms** (WebAssembly, 32-bit Android). `list_join` and f-strings added up the length of their result in a way that can pass the size limit there; both check as they add. `datetime_offset` no longer converts an instant after 2038 to a 32-bit `time_t`, which is undefined; it gives `0`, as it does when the system cannot say.
- **Fixed: `cuffc --ast` showed a number literal with six significant digits** (`Number(1.23457e+06)` for `1234567`). It shows the number as a script would print it.
- **Added: `cuffc --bytecode`** runs a script and prints each piece of bytecode at the moment it is compiled, in order with the program's own output. `Interpreter::Config::onCompiled` gives an embedder the same hook.
- **Changed: `%` and the text of a number.** `%` on two whole numbers takes an integer route, and a whole number is written as text without `snprintf`. The results are the same bit for bit, including the sign of a zero remainder.
- **Added: tests of the machine's other routes.** `-DCUFF_DYNAMIC_NAMES` builds an engine that looks every name up at run time (ordinary code takes that route only for a name the compiler cannot settle) and `-DCUFF_VM_SWITCH` one that jumps between instructions through a `switch` (what a compiler other than GCC and Clang gets). `tests/fuzz.py` runs generated programs through two builds and reports any on which they disagree. The `Sanitizers` workflow has a job that runs the suite on both builds and the comparison on all three.
- **Added: test cases.** `functions/recursion_depth`, `phenomena/recursion_depth` (and its entry in `phenomena.md`), `values/self_assignment`, `classes/init_return_value`, `errors/control/loop_each_map_key_type` and `loop_each_str_char_type`, `errors/collections/constant_map_element_write`, `errors/limits/stack_budget_default_values` (in place of `stack_budget_nested_recursion`, which no longer fails), `phenomena/regex_run_length` (and its entry in `phenomena.md`); `errors/text/regex_recursion_limit` repeats a group, since a repeated character no longer reaches the limit. Unit tests for where each kind of error is drawn from, for what does and does not use native stack, for how URLs are read and redirects resolved, for a request made with more than 1,024 files open, and `locale_test.cpp` for scripts under a German and a Turkish locale.
- **Removed: `engine/interpreter/Environment.h` and `Signals.h`.** Scopes are registers of a frame, and `return`, `stop` and `skip` are jumps.
- **Changed: documentation.** `architecture.md`, `how-it-works.md`, `resource-limits.md`, `source-map.md`, `extending.md`, `testing.md`, `ci.md`, the FAQ, the embedding guide, `limits.md` and the entry for `E4-017` describe the engine as it is; `network.md` says how an address is read and a redirect resolved, `patterns.md` what each matching budget counts, and `phenomena.md` why a repeated group stops where a repeated character does not. Design notes 67 to 70 record the decisions, what was measured, what was tried and not adopted, and what the review of the engine around the machine found.
- **Checked, and not checked.** GCC and Clang on Linux, with `-Wall -Wextra -Werror`; the whole suite under AddressSanitizer and UndefinedBehaviorSanitizer (with GCC, and with Clang and its float checks), with checked containers (`-D_GLIBCXX_DEBUG`), and the threads and limits tests under ThreadSanitizer; every library function and method called with edge-case arguments, and 8,000 mutated programs, under the Clang sanitizers; the MinGW-w64 build of `cuffc` and of every unit test, run under Wine (where the German-locale half of `locale_test.cpp` runs), with the same output as Linux on every example and test; the network client against local servers, on Linux and under Wine; `tests/run.ps1` under PowerShell 7 on Linux; the WebAssembly build, made with Emscripten 3.1.6 and run under Node 22 on every example and test. There, a script's runaway recursion ends in `E4-017` where 5.1.0 overflowed the JavaScript stack, a repeat such as `a+` runs over any length of text where 5.1.0 overflowed it within a thousand characters, and `fib(30)` takes 166 ms where it took 932 ms (the best of three runs each); three programs whose nesting is inside the engine (a default value that makes its own class, and the repeated groups of `regex_recursion_limit` and `phenomena/regex_run_length`) still overflow the JavaScript stack before the engine's own limits are reached, as [known limitations](reference/known-limitations.md) says. Not checked: macOS, Windows itself, a browser, and the Emscripten version the release is built with.

---

## v5.1.0 - 2026-11-10

## Description

- **Added: [`DLC:datetime`](reference/dlc/datetime.md).** Calendar dates and times: `datetime_parts`, `datetime_make`, `datetime_format`, `datetime_parse` and `datetime_offset`. An instant is the number of seconds `time_now()` gives, a time zone is an offset in minutes east of UTC that the script passes in (the library has no time zone database, and `datetime_offset` reads the machine's own), and one pattern (`YYYY-MM-DD[T]HH:mm:ss.SSSZ`) writes and reads text. A date that does not exist, or text that does not fit, gives `empty`; an instant outside years 1 to 9999 is `E4-025`.
- **Added: folders in [`DLC:filesystem`](reference/dlc/filesystem.md).** `file_isdir`, `file_list` (the names in a folder, sorted by bytes), `file_makedir` (also the missing folders on the way), `file_removedir` (an empty folder only), `file_copy` and `file_move`. Neither of the last two replaces an existing destination, nothing removes a folder that has something in it, the allowed folder itself is never moved or removed, and every path goes through the same sandbox check as before, symbolic links included.
- **Changed: a variable is looked up a little faster.** The result of a lookup is the slot and its scope, two pointers that come back in registers, where 5.0.0 returned three fields through memory. Counted in instructions on the benchmark programs, a store into a variable or field in a hot loop now costs 3.5% more than in 4.0.1 (it was 8.5% in 5.0.0), a function call or object creation 2.2% to 2.3% more, and the rest 1.4% or less.
- **Fixed: the cost figures of 5.0.0.** The "4% to 7%" in the 5.0.0 notes came from wall-clock times, which vary by about 5% between two runs of the same binary, and understated the cost. Cost is now counted in instructions, which do not vary (design notes, item 65).
- **Changed: one function that nothing called is removed**, `utf8::boundaries`. `ValueMap::getMutable` is also unused inside the engine and stays, because it is public and an embedding program may call it.
- **Checked, nothing to change: stability and build flags.** About 146,000 mutated and generated programs (every built-in with extreme arguments, random patterns, random JSON, edited examples) ran under AddressSanitizer and UndefinedBehaviorSanitizer with no crash, no hang and no report, and the threads test is clean under ThreadSanitizer. `-O2`, `-Os`, `--gc-sections` and hidden visibility were measured and not adopted (design notes, item 65).

---

## v5.0.1 - 2026-11-09

## Description

- **Changed: a variable is looked up a little faster.** The result of a lookup is the slot and its scope, two pointers that come back in registers, where 5.0.0 returned three fields through memory. Counted in instructions on the benchmark programs, a store into a variable or field in a hot loop now costs 3.5% more than in 4.0.1 (it was 8.5% in 5.0.0), a function call or object creation 2.2% to 2.3% more, and the rest 1.4% or less. The stripped `cuffc` is the same size as 5.0.0.
- **Fixed: the cost figures of 5.0.0.** The "4% to 7%" in the 5.0.0 notes came from wall-clock times, which vary by about 5% between two runs of the same binary, and understated the cost. Cost is now counted in instructions, which do not vary (design notes, item 65).
- **Changed: two functions that nothing called are removed**, `utf8::boundaries` and `ValueMap::getMutable`. The engine source is 0.5 KB smaller.
- **Checked, nothing to change: stability and build flags.** About 146,000 mutated and generated programs (every built-in with extreme arguments, random patterns, random JSON, edited examples) ran under AddressSanitizer and UndefinedBehaviorSanitizer with no crash, no hang and no report, and the threads test is clean under ThreadSanitizer. `-O2`, `-Os`, `--gc-sections` and hidden visibility were measured and not adopted (design notes, item 65).

---

## v5.0.0 - 2026-11-09

## Description

- **Behavior change: a name is bound in one shape everywhere, `TYPE NAME`, and `=` stores.** A declaration is `[constant] TYPE NAME = value`, and an assignment is `NAME = value` (also `items[2] = 0`, `player.score = 10`, `.x = 1` in a `with` block). `set` and `change` are removed, and `to` is left only in `add x to place`. The same shape is used by the other places that give a name a value: `loop repeat number i = 1 ~ 3 do:`, `loop each str word in words do:`, `or_else as Error e do:`, parameters (`func f(number a, str greeting = "Hello")`) and class fields (`private constant number MAX = 10`). `loop repeat` takes a type that accepts numbers and checks it once before the first pass; `loop each` checks every element it takes. Every old form is a syntax error (`E2-001`) whose hint says what to write, and `E1-007` (`=` where `to` was needed) is removed.
- **Behavior change: a variable keeps the type it was declared with.** A store into a variable, parameter, field or loop variable checks the value against the declared type (`E4-020`; a field is checked on every store and not only when the object is made, and `phenomena.md` loses the entry that said otherwise). A class accepts its own objects and those of its children, and `object` any object. The new type **`any`** accepts every value and is how a variable that holds different types is declared. **`empty` is a type with one value, `empty`**; the rule that every type accepts `empty` is removed. So the result of `find`, `match` or `file_read`, which may be `empty`, is stored in an `any` variable (`any hit = find(text, p"[num]+")`), and so is a field that is `empty` until it is set (`any next = empty`). The one exception: a declaration whose expression fails and is recovered by `or_else` binds its name to `empty` before the handler runs, and the handler may assign it.
- **Behavior change: every parameter has a type**, written before its name (`any` takes every value), and a default is `= value` and no longer `to value`.
- **Behavior change: a name is declared once per function (`E2-010`).** Declaring it again in the same block, in a block inside it, or as a parameter, loop variable or `or_else` name is a syntax error that is found when the program is read; assign to the first variable instead. A name declared in a block can be declared again after the block, two blocks side by side may use the same name, and every function, method, module and `cuffsh` entry starts with no names. How a variable is found at run time is unchanged.
- **Behavior change: every reserved word is reserved, and there are 43.** `add`, `to`, `in`, `global`, `not` and `from` can no longer be names of variables, functions, parameters or loop variables. `set` and `change` are no longer keywords and can be names. `at` is new.
- **Behavior change, and the only one that does not fail by itself: `remove at N from xs` removes by position, and `remove V from xs` removes by value for every type.** In 4.x a number meant a position, so `remove 2 from items` removed the second element; it now removes the first element equal to `2`, or fails with `E4-015` if there is none. Search a program for `remove` followed by a number or a number variable.
- **Added: hints for the removed forms.** `set number x to 1`, `change x to 2`, `loop repeat i to 1 ~ 3`, `loop each x in xs`, `or_else as e` and `func f(a)` each fail with a hint that shows the new spelling (`tests/errors/syntax/`, `syntax_test.cpp`).
- **Changed: documentation, examples and tests are written in the new syntax.** The documentation check runs 217 examples. `language.md`, `grammar.md`, `classes.md`, `errors.md` (with `E2-010`), the glossary and the design notes (items 62 to 64) describe the new rules, and `cuffsh.md` says that a later entry may declare a name again.
- **Changed: cost.** Stores into a variable or field in a hot loop are 4% to 7% slower on the benchmark programs; the others are within ±3%. The engine source grew by 8.7 KB (1.5%) and the stripped `cuffc` by 8 KB (1%). A variable takes no more memory: its type is kept in padding of its slot.

How to rewrite a 4.x program:

| 4.x | 5.0.0 |
| :--- | :--- |
| `set number n to 5` | `number n = 5` |
| `set constant number MAX to 10` | `constant number MAX = 10` |
| `change n to n + 1` | `n = n + 1` |
| `change items[2] to 0`, `change player.score to 10`, `change .x to 1` | `items[2] = 0`, `player.score = 10`, `.x = 1` |
| a field `set number x to 0` in a class | `number x = 0` |
| `loop repeat i to 1 ~ 10 do:` | `loop repeat number i = 1 ~ 10 do:` |
| `loop each word in words do:` | `loop each str word in words do:` |
| `or_else as e do:` | `or_else as Error e do:` |
| `func f(a, list b, c to 1)` | `func f(any a, list b, any c = 1)` |
| `set str hit to find(text, p"[num]+")` | `any hit = find(text, p"[num]+")` |
| `set Node next to empty` in a class | `any next = empty` |
| `remove 2 from items` (the second element) | `remove at 2 from items` |
| a variable that is given values of different types | declare it `any` |
| the same name declared twice in one function | declare it once, then `name = value` |
| a variable, function or parameter named `add`, `to`, `in`, `global`, `not` or `from` | another name |

---

## v4.0.1 - 2026-11-07

## Description

- **Behavior change: the body of a block written on its own lines must be indented.** A line after `if ... do:`, `else do:`, `loop ... do:`, `with ... do:`, `func ... do:`, `class ... do:` or an `or_else` handler that is not one level deeper than the header was accepted before, because `end` alone closes a block; it is a syntax error (`E2-001`) now, and the hint says to indent the body one level deeper. A line indented deeper than the rest of its body is also rejected (`unexpected indentation`). Unchanged: a body that is empty (`end` or `else` right after the `do:` line), the one-line form (`if x is 1 do: print("one") end`), and the lines of a bracketed list, map or argument list. The examples, the tests and the documentation already followed the rule, so nothing in them changed.
- **Changed: the error report.** The message now sits beside the marks, the line carries its number, and the hint follows after a blank line:

  ```text
  [E2-001] Syntax Error at line 1, column 5
    |
  1 | set returnable func add(number a, number b) do:
    |     ^^^^^^^^^^ a function declaration does not start with 'set'

    hint: write `func`; return works in every function
  ```

  The marks cover the whole token the error is about (a name, a number, a string, an operator) instead of one column. `cuffc` and `cuffsh` still print `ERROR: ` before the first line, and the error code stays on the first line. An error with no source line to draw keeps the message on the first line. A program that reads the report (rather than the code) has to expect the new layout; the line and column on the first line are as before.
- **Fixed: errors that pointed at the wrong place.** A call is reported at the function's name and not at its `(`, a member or method at its name and not at the `.`, an unknown class in `set` at the type, a wrong value or a bad constant name at the variable's name, and `change` of a variable that does not exist at that variable. The same holds inside an f-string.
- **Added: tests.** `syntax_test.cpp` checks the rule for each kind of block, with tabs, and for the cases that stay allowed; `tests/errors/syntax/block_body_not_indented` is the error case.

---

## v4.0.0 - 2026-11-04

## Description

- **Behavior change: the syntax is cleaned up, and a program written for 3.x has to be rewritten by hand.** Every form that was removed is a syntax error (`E2-001`) whose hint says what to write, so an old program stops with a message and never quietly means something else, apart from the three changes listed separately below. The table at the end of this entry lists every change with the form to write instead.

- **Behavior change: `change`, `add` and `remove` take the same kind of target, a place.** A place is a name, `self` or a `.name` of a `with` block, followed by any number of `[index]` and `.field`. `add 5 to grid[1]` adds to the inner list, `remove "x" from self.items` removes from a field, and `change grid[2][3] to 0` changes an item, all by one rule. The statement `replace items[2] to "x"` is gone (`change items[2] to "x"`). **A program that has `add X to NAME[i]` or `remove X from NAME[i]` means something different now:** in 3.x the target ended at the name and the `[i]` after it was read as a list of its own; now the target is the element `NAME[i]`. Search a program for `add ... to NAME[` and `remove ... from NAME[`.

- **Behavior change: `is` only compares values.** It no longer reads a string on its right as a pattern, so `code is "[num]4"` is an ordinary comparison with that text and is false. Write `code matches p"[num]4"`. The case-insensitive `IS` is removed (`answer matches p"yes"i`). Two objects are `is` equal only when they are the same object; two patterns when their source and flags are the same.

- **Behavior change: functions are declared with `func`, with `async` and `pure` in front.** `set returnable func f()` is `func f()`, and `set async pure func f()` is `async pure func f()`. `returnable` is removed because every function can `return` a value, and a function that ends without one gives `empty`. `E4-016` now means `return` with a value outside any function.

- **Behavior change: `change x to global` is `global x`**, a statement written before the names are used, which may name several variables (`global a, b`).

- **Behavior change: the text statements are functions, and patterns are values.** `find P from T`, `match T from P`, `replace P in T to R`, `split T by P` and `count P in T` are `find(T, p"P")`, `match(T, p"P")`, `replace(T, p"P", R)`, `split(T, p"P")` and `count(T, p"P")`, with the text first. The flag `g` is gone: `find_all` and `replace_all` do what it did. A pattern is written `p"..."` and is *raw*: the text between the quotes goes to the pattern parser as written, so a backslash in a pattern is written once, not four times (`p"a\\b"`), and the only escape the literal reads is `\"`. The flags `i` and `m` follow the closing quote.

- **Behavior change: 11 reserved words are added and 13 are removed, 44 in all.** `class`, `each`, `extends`, `fail`, `isa`, `matches`, `private`, `self`, `skip`, `super` and `with` can no longer be names of variables, functions or parameters. Rename them. `IS`, `by`, `count`, `find`, `replace`, `split`, `returnable` and the type names `boolean`, `list`, `map`, `match`, `number` and `str` are no longer reserved: a type name is a type only where a type may stand (`set list items to []`, a parameter `list items`) and is an ordinary name everywhere else, so `set list list to [1]` is valid.

- **Removed: `&&` and `||`.** Write `and` and `or`; the hint says so. Also removed: `replace NAME[i] to value`, `set` and `returnable` before `func`, `change x to global`, the five text statements and their flag `g`, and `IS`.

- **Added: classes and objects.** `class Player do: ... end` declares fields (`set number x to 0`), methods (`func`) and, if wanted, the constructor `init`. `Player("Ann")` makes an object, `player1.sayhello()` calls a method, `self` is the object inside a method, `class Hero extends Player` inherits and `super.sayhello()` calls the parent's method. A member marked `private` can be used only by the methods of its class. Objects are shared like lists and maps, `is` compares identity, `copy(obj)` makes a shallow copy, `obj isa Player` tests the class, and `Player` and `object` are types for variables and parameters. A `print` of an object shows `<Player>` unless its class has a `to_str` method, `to_json` writes the public fields, and a `set constant` field must be written in capitals and can be set only by `init`. A class is declared at the top level of a file and may be used above its declaration. The reference is [classes](reference/classes.md) and the tutorial [classes and objects](guide/classes-and-objects.md).

- **Added: `with object do:`.** Inside the block the object's members can be used by their plain names (`sayhello()`, `change speed to 5`) and as `.name`. A name is looked up as a variable of the block, then as a member, then in the rest of the program. `with` opens a scope of its own.

- **Added: errors are objects.** `or_else as err do:` gives the handler an `Error` with `message`, `code`, `line`, `column` and `hint`, for every error the handler can catch. `fail "message"` or `fail Error("message")` raises an error of the program, reported as `E7-001`, a new category that `or_else` can catch, and a class that `extends Error` raises its own kind (`fail NotFound("x")`, tested with `err isa NotFound`). `fail err` inside a handler raises the same error again.

- **Added: patterns as values.** `p"..."` has the type `pattern`; `set pattern p to p"[num]+"` and `text matches p` work, a pattern can be passed to a function, and `pattern(text)` or `pattern(text, "i")` builds one while the program runs. `matches` tells whether a whole `str` fits a pattern.

- **Added: `loop each`, `skip` and default parameters.** `loop each item in items do:` visits the items of a list, the keys of a map or the characters of a text, and `skip` goes on with the next pass. A parameter may have a default (`func greet(str name, str word to "Hello")`), which is worked out at each call.

- **Added: methods on built-in values.** A library function whose first argument is the value it works on can be called as a method: `text.upper()` is `str_upper(text)`, `scores.sort()` is `list_sort(scores)`, `text.find(p"[num]+")` is `find(text, p"[num]+")`. The library must be loaded with `use` as before, and the function form still works. `copy(x)`, also written `x.copy()`, makes a copy of a list, a map or an object, one level deep.

- **Added: error codes `E4-031` to `E4-041` and `E7-001`.** They cover an unknown class, a class that inherits from itself, a member that does not exist, a `private` member used outside its class, `.name` or `with` on something that is not an object, a class inside a block, a member declared twice, a class named like a function or another class, a class name without a capital, a method used as a value, and a `pure` function that changes a field. `E4-004` also covers a constant field whose name is not in capitals. `E4-026` covers three new limits: 64 ancestors of a class, 1,024 members of a class and 4,096 classes in a program. Every code has an example in the error catalogue that the documentation check runs.

- **Changed: `cuffsh`, the tools and the examples follow the new syntax.** The shell knows that `class`, `with` and `loop each` open a block, and keeps the classes of a session (declaring a class again replaces it for objects made afterwards). The syntax tree printed by `cuffc --ast` shows the new nodes, and the function pages of the documentation list the method form of each function. The examples are rewritten as a course: `01` to `12` take one subject each, in order, from `print` through text and patterns, errors, `async`, classes, inheritance and `with`; `13` to `15` load a module, use the libraries and work with a file; `16` to `19` are small programs of the kind people write (a word count, an inventory, a bank account, a log summary).

- **Changed: the documentation is written for 4.0.0.** The grammar, the language reference, the pattern reference, the error catalogue, the limits, every library page, the guides, the cookbook and the FAQ describe the new language, with the new reference [classes](reference/classes.md) and the new guide [classes and objects](guide/classes-and-objects.md). The design notes record the decisions of this release from item 46 on. The documentation check runs 217 examples, up from 148.

- **Added: tests, grouped by the part of the language they check.** `tests/cases/` and `tests/errors/` are divided into `syntax`, `values`, `operators`, `collections`, `control`, `functions`, `errors`, `classes`, `modules`, `text`, `libraries`, `limits` and `phenomena`, and `tests/README.md` says which productions of the grammar each area answers for. There are 146 error cases (84 in 3.5.1), 66 cases (32 in 3.5.1), 19 examples and 13 example errors, and nine unit tests with 2,550 checks: `syntax_test.cpp` for what the parser accepts and refuses, `classes_test.cpp` for the object model and the `with` lookup order, `phenomena_test.cpp` for what has been printed when an error ends a run, more limits (module depth and size, the regex step and time budgets) in `limits_test.cpp` and `regex_test.cpp`, and a threads test that declares classes and makes objects on every thread. The new `python3 tests/coverage.py` asks the engine what it contains and fails when an error code that can be raised, a library function, a built-in method or a production of the grammar is touched by no test; it runs in CI.

- **Added: [How it works](internals/how-it-works.md) and [Phenomena](guide/phenomena.md).** The first says what the engine does while a program runs: the four steps of a run, scopes, calls, how values are shared, loops, errors and the `async` queue. The second lists fourteen behaviours that follow from those rules, such as functions being known before the first line runs, a loop working from the items it started with, and `0.1 + 0.2` printing as `0.3` while not being `is 0.3`. Each has a program that is also a test, and `tests/coverage.py` fails if a program in the guide stops being the test.

- **Fixed: the build failed with clang on macOS.** `Interpreter` has a private base class with a virtual function and no virtual destructor, and clang's `-Wdelete-non-abstract-non-virtual-dtor` is an error under `-Werror`. `Interpreter` is now `final`, which is what it always was.

- **Fixed: a line break inside a string literal was a carriage return and a line feed when the file used CRLF.** `length()` of a two-line literal was one more on Windows than on Linux and macOS, so the same program printed different text. A line break in a literal is now one `\n` on every platform. `*.cuff` files are checked out with LF line endings, and `phenomena_test.cpp` runs the same literal with both endings.

- **Fixed: `cuffsh`'s test of a failing `async` job looked for a file that had moved**, so it passed without checking anything. It now finds the file, and stops if it is missing.

- **Changed: the engine is faster.** A value is now a tag and a payload written out by hand instead of a `std::variant`, so copying, moving and dropping a number, a boolean or `empty` costs a few instructions and no call, and the pattern matcher no longer allocates for every step. Measured on one machine against 3.5.1, best of five: a loop of 400,000 iterations 48.9 ms to 34.9 ms, recursive `fib(24)` 30.6 ms to 23.8 ms, pattern matching and text functions over 100 KB 54.7 ms to 26.7 ms, random numbers 30.0 ms to 23.9 ms. One million method calls take 133 ms, down from 237 ms. `change self.name to value` and `change variable.name to value` skip the general walk of a place. Behaviour is unchanged: the whole suite passes under AddressSanitizer and UndefinedBehaviorSanitizer with assertions on, and a mutation fuzz of 3,000 programs found nothing.

### Migrating from 3.x

| 3.x | 4.0.0 |
| :--- | :--- |
| `set returnable func f(a) do: ... end` | `func f(a) do: ... end` |
| `set async pure returnable func f()` | `async pure func f()` |
| `change total to global` | `global total` |
| `replace items[2] to "x"` | `change items[2] to "x"` |
| `add 5 to grid[1]` (added to `grid`) | `add 5 to grid[1]` (adds to the inner list) |
| `if code is "[up]2-[num]4" do:` | `if code matches p"[up]2-[num]4" do:` |
| `if answer IS "yes" do:` | `if answer matches p"yes"i do:` (or `is`) |
| `set str p to "[num]+"` and `x is p` | `set pattern p to p"[num]+"` and `x matches p` |
| `find "[num]+" from text` | `find(text, p"[num]+")` |
| `find "[num]+" from text g` | `find_all(text, p"[num]+")` |
| `match text from "(a)(b)"` | `match(text, p"(a)(b)")` |
| `replace "a" in text to "b" g` | `replace_all(text, p"a", "b")` |
| `split text by "[sp]+"` | `split(text, p"[sp]+")` |
| `count "a" in text i` | `count(text, p"a"i)` |
| `"a\\\\b"` (one backslash in a pattern) | `p"a\\b"` |
| `a && b`, `a \|\| b` | `a and b`, `a or b` |
| a variable named `each`, `skip`, `with`, ... | the same name with a trailing underscore, or another name |
| index loop `1 ~ length(items)` | `loop each item in items do:` |


---

## v3.5.1 - 2026-10-28

## Description

- **Fixed: `DLC:random` was not safe to use from several threads at once.** The generator is one per process and was shared without a lock, so two programs on different threads that called `random_int`, `random_float`, `random_choice`, `random_shuffle` or `random_seed` together could corrupt it (ThreadSanitizer reported a data race). Every use of the generator is now locked. Seeded sequences are the same as before, and a single program is not measurably slower.

- **Behavior change: `input()` no longer returns the carriage return of a CRLF line on Linux and macOS.** A line that ended in `\r\n` was returned with a trailing `\r`, so `input() is "yes"` failed for input written on Windows, while Windows itself and `file_readlines` already dropped it. A program now reads the same text from a file written on any platform. A carriage return inside a line is kept.

- **Behavior change: `cuffsh` exits with status 1 when a script it was given through a pipe or a redirect fails**, as `cuffc` does, and with 0 when the script ran. It used to exit with 0 either way, so a shell script or a CI job could not tell. An interactive session still ends with 0.

- **Changed: the `User-Agent` of `DLC:network` is `CuffScript (+DLC:network)`.** It named version 1.7, which was never kept up to date. The error for an `https://` address points at the `DLC:network` page.

- **Fixed: the usage text of `--no-network` and `--no-filesystem`** said they disable the `use` line. They switch the library off: `use` succeeds and every call raises `E5-005`. The usage text now says that.

- **Fixed: examples and statements in the documentation that did not match the engine.** The pattern reference had examples that failed (`"<tag>[any]*</tag>"` is `E3-001`, because `<` begins a named capture; `set match ... to find ...` is `E4-020`) and one that could never run (`match` finding nothing gives `empty`, not an error). Besides those it now says what the engine does for `match` (it searches), unknown words in brackets (a set of letters), `|`, `~`, `<`, `>` and `]` in patterns, optional groups, flags per statement, and the exact shapes of `[int]`, `[float]`, `[email]`, `[phone]` and `[url]`. The language reference now says that `return` with a value outside a function is `E4-016`, that `length` and `contains` come with the string, list or map library and `index_of` with the string or list library only, that `set` requires its type, that a `repeat` range is never empty (`1 ~ 0` runs twice), that the target of `add` and `remove` is a plain name, how a constant map is protected, and how numbers are displayed. The library pages describe `to_number`, `str_pad_left`, `str_pad_right`, `list_range`, the JSON reader, the network client's redirects and the filesystem functions' failure values as they behave, and the module guide describes `use ... from` paths as they are resolved.

- **Fixed: the error catalogue and other stale text.** The descriptions of `E2-009`, `E3-001`, `E3-004`, `E3-007`, `E3-009` and `E5-005` now match when the engine raises them. `SECURITY.md` named `get` and `post` instead of `network_get` and `network_post`, the extending guide and the design notes cited files and versions that do not exist, and the question issue template used `#` comments and commands that do not exist.

- **Added: documentation.** An installation guide for Linux, macOS and Windows, a cookbook, a FAQ, the grammar of the language and of patterns, a glossary, a C++ API reference, a list of known limitations, a description of the continuous integration, a map of the source files, and `SUPPORT.md`. Every error code a program can raise is explained in the catalogue with an example that the documentation check runs, the pages of all ten libraries describe each function's arguments, edge cases and errors, and `examples/embedding` is a complete C++ program that hosts the engine. The documentation check runs 148 examples, up from 30. Bug report and feature request issue forms and a rewritten `CONTRIBUTING.md` complete the repository's community files.

- **Added: tests.** `builtins_test.cpp` covers `input()` with LF and CRLF endings and the behaviour of `DLC:random`; the threads test now draws random numbers on every thread; the shell tests check the exit status of piped scripts.

---

## v3.5.0 - 2026-10-20

## Description

- **New: `and` and `or`.** `a and b` and `a or b` combine conditions, and `&&` and `||` are other spellings of them. The operands can be of any type (the usual falsy values apply) and the result is always a `boolean`. The right operand is evaluated only when the left one does not already decide the result, so `x is not 0 and 10 / x > 1` never divides by zero; a chain of hundreds of operands stops early too. They bind looser than `!`, which binds looser than a comparison, so `!x is 3` still means `!(x is 3)`.

- **New: `%` and `**`.** `%` is the remainder of a division and takes the sign of the divisor, like `math_mod` (`-7 % 3` is `2`). `**` raises to a power, groups to the right and binds tighter than a unary minus on its left (`-2 ** 2` is `-4`, `2 ** 3 ** 2` is `512`), like `math_pow`. Both operators and both functions now run the same code (`engine/common/Arithmetic.h`), so results and refusals agree: a remainder by zero and `0 ** -1` are `E4-006`, a negative base with a fractional exponent or a result too large to represent is `E4-025`, and a non-number operand is `E4-005`.

- **Behavior change: `and` and `or` are reserved words.** A program that used either as the name of a variable, function or parameter must rename it. A lone `&` or `|` is a syntax error that names the doubled spelling (`&&`, `||`), as `=` names `to`. `==` and `!=` are still not operators; equality is `is` and `is not`.

- **Fixed: on Windows, an error thrown inside a function crashed `cuffc.exe` built with GCC at `-O2 -flto` or `-O3 -flto`.** Every error report from inside a function and every `or_else` around a failing call ended in an access violation (14 tests of the Windows job). `stackPointer()` used `__builtin_frame_address`, which gives the functions that inline it a frame pointer; GCC then describes the saved `xmm6`-`xmm15` of such a frame wrongly to the Windows exception unwinder, so an exception passing through it returned those callee-saved registers corrupted to the catching function. On Windows the engine now takes the address of a local variable instead, and the build flags are unchanged. The cause was found by reproducing the failure with a MinGW cross compiler under Wine; the design notes describe it.

- **Fixed: `cli/tests/run_tests.ps1` skipped the comparison of `cuffsh` with `cuffc` on Linux and macOS, and failed the interactive suites on Windows.** The folders it compares were written with backslashes, so PowerShell 7 outside Windows found none of them. The interactive suites drive a POSIX pseudo-terminal (`pty`, `termios`, signals) that Windows does not have; they are now reported as not applicable there instead of failing, and the unused `pywinpty` requirement is gone.

- **New: the shell workflow runs on Windows.** `repl-test.yaml` builds `cuffc.exe` and `cuffsh.exe` with MSYS2's MinGW-w64 and runs the native checks of `run_tests.ps1` (piped scripts, error text, Korean paths, flags, limits, and `cuffsh` against `cuffc` over every shipped script). It also runs when `Makefile.win` changes.

- **Fixed: `tests/run.sh` ignored `CXX`.** The unit tests were always built with `g++`, although the documentation lists `CXX`; it is honoured now. The unit-test binaries are built in a private temporary directory instead of fixed names in `/tmp`, so two runs no longer overwrite each other. `*.sh` files are checked out with LF line endings on every platform.

- **Tests and documentation.** New cases for `%`, `**`, `and`, `or`, short-circuit evaluation and the precedence of all of them, error cases for each refusal and for a lone `&` or `|`, and unit tests that run long `and` / `or` / `**` chains under a small stack. The language reference (precedence table, arithmetic, logic, reserved words), the tour, the `math` page and the error descriptions of `E4-006` and `E4-025` describe the new operators; the design notes record the decisions (items 44 and 45).

---

## v3.4.0 - 2026-10-14

## Description

- **Fixed: an incomplete statement was reported on the line after it.** A statement that stopped early (`set number x to` followed by another line) pointed the caret at the next statement, and a block with no `end` pointed at an empty line past the end of the file. Errors now sit on the statement's own line, at the point where it ends, and a missing `end` says where the block was opened.

- **Fixed: errors from imported files were drawn from the wrong file.** An error inside a module's function or top-level code used the module's line and column but showed the importing file's line, and an error in a function declared by an earlier `cuffsh` entry showed the current entry. An error now carries the text it points into, so the report shows the right line and names the file (`Runtime Error in './lib/ratio.cuff' at line 3`). A module that fails to parse (`E5-002`) shows the `use` statement and then the module's own line and column.

- **Fixed: an error inside an f-string's braces pointed at the start of the f-string.** In `print(f"fib(10) = {fib(10)}")` a failing call put the caret under the `f`, because everything in the braces was placed at the literal's location. The error is now reported at the call itself, also after escapes such as `\t` or `\"`, after Korean text, and when the literal runs over several lines.

- **Behavior change: columns count characters, and the caret follows display width.** `column` used to count bytes, so a Korean string earlier on a line made the headline disagree with the caret. It now counts characters. The caret copies tabs and gives wide characters two columns, so it lines up in a terminal. Offsets are still bytes.

- **Fixed: a UTF-8 byte order mark at the start of a file was rejected by `cuffc`.** The engine now ignores it, as the shell already did.

- **Behavior change: text left over inside an f-string's braces is an error.** `f"{n 2}"` used to evaluate `n` and silently ignore `2`; it is now `E2-001`, and errors in an f-string expression name the expression.

- **Fixed: a program the parser accepts could still fail, or crash a small thread.** A chain of operators, indexes or slices just under the expression limit failed with `E4-017` because evaluating it used stack in proportion to its length. Such chains are now evaluated iteratively, and a long expression tree is freed iteratively too (it overflowed a 256 KiB stack when it was merely destroyed). A stack budget configured larger than the thread's real stack used to turn runaway recursion into a crash; it is now reduced to the stack that exists. The relationships between limits are checked at compile time (`static_assert`s in `Limits.h`) and covered by new tests.

- **Fixed: one `Session` per thread was a data race.** The table of identifier names shared by all threads was unsynchronised; it is now locked. A thread-safety test runs under ThreadSanitizer in the documented setup.

- **Fixed: the Windows build failed with MinGW-w64 from MSYS2.** `GetCurrentThreadStackLimits` is a Windows 8 function that headers declare only for a newer `_WIN32_WINNT` than this project targets, so `Attributes.h` did not compile there (older MinGW headers let it through). It is now looked up when first needed, which works with any header and on a Windows without it, where the engine uses its default stack budget.

- **Fixed: two shell tests failed on macOS.** The test harness took a closed pseudo-terminal to mean "still running" because macOS reports it as end-of-file where Linux raises an error, and the fuzzer wrote to a shell that had already exited (macOS refuses such a write). Both are handled; the shell itself did not change.

- **Fixed: calls queued by `async` survived an error.** When a queued call failed, the calls still waiting ran at the next `cuffsh` entry. The queue is now emptied when an error ends a run.

- **Behavior change: `cuffc` rejects unknown options and more than one script.** An unrecognised option used to be taken as the script's file name. `--help` now writes to standard output, and a file is read as bytes on every platform (a text-mode read on Windows changed line endings and stopped at a Ctrl+Z byte).

- **The shell follows the engine.** `cuffsh` no longer parses, runs or formats errors itself: it hands each entry to `cuff::Session` and prints the finished report, so its output is the same as `cuffc`'s by construction. `CuffEngine::Options` is now the interpreter's own configuration, and both programs read the engine's command-line flags through one function (`EngineOptionsCli.h`). **API change:** `CuffEngine::execute` no longer returns the syntax tree it ran.

- **Clearer syntax messages.** Messages say `end of line` and `end of file` instead of a quoted `'\n'` or `''`.

- **Faster reading of large programs.** The token list is reserved up front (about 9% faster tokenizing of a 3 MB program), and `cuffc` hands its source to the engine instead of copying it.

- **Documentation is organised and checked.** `docs/` is now `guide/`, `reference/`, `internals/` and `contributing/`, with a page for every library, `cuffc`, `cuffsh`, the built-in functions, the error catalogue, the limits and the architecture. Limits, error codes, the function index and the command-line help are generated from the code (`python3 tools/docs.py generate`), and `python3 tools/docs.py check` verifies links, library coverage, the version and that every runnable example prints what the page says. `SPEC.md`, `REGEX.md`, `IMPLEMENTATION_NOTES.md` and `EXTENDING.md` moved to `docs/reference/language.md`, `docs/reference/patterns.md`, `docs/internals/design-notes.md` and `docs/contributing/extending.md`.

- **Tests and workflows.** New unit tests for error locations, limits, and threads. `cli/tests/requirements.txt` lists the shell tests' Python packages. The shell workflow sets up a pinned Python instead of `--break-system-packages`, builds `cuffc` so the `cuffsh`-versus-`cuffc` comparison actually runs, prints tool versions, and also runs when the engine changes. `run_tests.ps1` expected the old four-digit error codes and its `-TimeScale` option never reached the tests; both work now. Unit tests link with `-pthread`.

---

## v3.3.1 - 2026-10-11

## Description

- **Fixed: errors at the start of a file could omit the first character of the source line.** Source-line extraction now handles an error at offset 0 correctly. Unexpected non-ASCII characters are also reported as complete UTF-8 characters instead of a single invalid byte, keeping the error message valid UTF-8.

- **Fixed: Unicode paths on Windows.** Filesystem DLC paths and imported module paths are now constructed from UTF-8, so non-ASCII names such as Korean filenames reach the filesystem unchanged. Added a filesystem test using a Unicode filename.

- **Fixed: digits after regex literals were parsed as repeat counts.** A run of digits after a literal character or a zero-width anchor is now treated as literal text; digits following a consuming token, set or group still specify repetition. Added regression coverage for dates, version strings, anchors and phone-number patterns.

- **Network-free builds.** Defining `CUFF_DISABLE_NETWORK` omits the socket client and its platform headers. `DLC:network` remains loadable in that build, but `network_get()` and `network_post()` report that the feature is unavailable. `Makefile` and `Makefile.win` accept `EXTRA_CXXFLAGS` for this and other optional build flags.

- **DLC registration is now table-driven.** Library names, registration functions and the unknown-library hint come from one shared table, while network and filesystem host settings are grouped in `DLCOptions`. The `list_join()` type-error hint was also corrected to refer to `to_str()` directly.

- **Windows builds and tests now run in CI.** The workflow builds the engine with MinGW, runs `tests/run.ps1`, and builds the interactive shell. The PowerShell test runner now supports `CUFFC`, `CXX` and `UNIT_FLAGS`, works when launched outside the repository directory, and reports failed test names; the Unix CLI test runner also prints failing checks instead of only suite summaries.

---

## v3.3.0 - 2026-10-08

## Description

- **Functions saw globals without a bridge.** `Environment::resolve()` fell back to the global scope
  when a name was not found in a function, so a function could read any global, and
  `change g to 99` silently overwrote one with no `global` declaration. A function now resolves only
  its own locals plus the names it bridged with `change x to global` (reads, `change`, and
  `add`/`remove`/`change x[i]`; `constant` globals included). An unbridged global gets a message
  that says so and hints at `change x to global`; in a `pure` function it is still
  `PureFunctionGlobalAccess` (E4-027). **Behavior change:** any function that read a global without
  bridging it now fails with `UndefinedVariable` (E4-001); `examples/02_comprehensive_demo.cuff`
  and `examples/lib/greetings.cuff` were updated accordingly.
- **`DLC:network`: chunked responses could exceed the 8 MiB cap.** A hostile chunk size such as
  `ffffffffffffffff` wrapped around the size check and the client buffered until the 15 s deadline
  (measured 642 MiB). It is now rejected immediately.
- **`DLC:network`: `http://[::]/` bypassed the private-address block** (the IPv6 unspecified address
  reaches the local host on Linux). It is now blocked like `::1`.
- **`file_remove` deleted empty directories.** It now removes regular files only.
- **`[int]` matched a bare `+` or `-`**, e.g. `"+5" is "[int][one:5]"` was true.


- `remove <key> from <map>` is about 2x faster for keys near the front of a large map (it no longer
  re-hashes every later key); removing the last key is still O(1).
- `cuffsh` accepts `--no-filesystem`, as `cuffc` already did.
- `tests/run.sh` takes `CUFFC` and `UNIT_FLAGS` from the environment (for ASan/UBSan runs) and falls
  back to `gtimeout`, or no timeout, where `timeout` is missing (stock macOS).


- All documentation is in English (`SPEC.md`, `REGEX.md`, `IMPLEMENTATION_NOTES.md`,
  `EXTENDING.md`, `examples/README.md`), as are the comments and demo output in `examples/` and
  `tests/`. Hangul that exists as UTF-8 test data was kept.
- `SPEC.md` section 10 states the new scope rule; section 13 documents `file_remove`'s file-only
  behavior; the comprehensive example mirrors `examples/02_comprehensive_demo.cuff`.
- `REGEX.md`: `[nl]` is `\n` or `\r` (a `\r\n` pair is two characters); `find ... g` with no match
  returns `[]`; syntax errors are raised at parse time; a run of digits after any atom is a repeat
  count, so `010-[num]4` became `[one:010]-[num]4` in the examples; the `[str!]{8,}` example, which
  was not valid and never matched, became `[!sp]8~`.
- `IMPLEMENTATION_NOTES.md`: new item 40; fixed the `Utf8.h` path, the regex recursion limit
  (3,000, not 20,000), and the "unresolved" reserved-words note (fixed in item 28); item 11 now
  records that self-referencing lists/maps are never freed. `EXTENDING.md`: `pure` enforcement
  description updated, and a reference to a nonexistent "Deferred implementations" section removed.
- `SECURITY.md`, `cli/README.md`, `tests/README.md` updated (including how to run the suite under
  ASan/UBSan).


- New: `global_bridge_required` (case), `global_read_without_bridge` and
  `global_write_without_bridge` (E4-001), `map_remove_reindex` (case), and
  `tests/unit/dlc_guards_test.cpp` (address policy incl. `::`, `file_remove`). `regex_test.cpp`
  covers `[int]`.

---

## v3.2.0 - 2026-10-05

## Description

- **New: several libraries in one `use` statement.** `use DLC:math, DLC:string, DLC:convert` loads all three; one `use` per line still works and gives the same result. Every item in the list needs its own `DLC:` prefix (`use DLC:math, string` is a syntax error). A dangling comma and a forgotten comma (`use DLC:math DLC:string`) each get a specific message instead of a confusing `unexpected token ':'`. An unknown library in the middle of a list (`E5-004`) is pointed at directly. `SPEC.md` still requires a module-load command to fit on one line, so a list cannot be continued onto the next line. `UseStmt` now holds a list of `{name, loc}` for the DLC form.

- **New: typed function parameters.** `set func add_num(number n1, number n2) do:`. Each parameter is `name` or `type name`, with `number`, `str`, `boolean`, `list`, `map` or `match`. Typed and untyped parameters can be mixed. Passing a value of another type is a runtime error, `ParameterTypeMismatch` (`E4-030`), reported at the call site. For `async` functions the check runs before the call is queued, so the error points at the call. `empty` is accepted by every type, the same rule as `set`. A type keyword counts as a type only when a name follows it, so `(number)` and `(number, x)` remain valid untyped parameters. Functions with no typed parameter skip the check entirely.

- **New: an interactive CuffScript shell, `cuffsh`.** Implemented `cuffsh` to allow users to execute scripts in a REPL environment. Added command-line options for script execution, timeout settings, and network configurations. Created a fuzz testing script to identify potential crashes and runtime errors in the shell. Developed a harness for testing terminal interactions, including escape sequences and cursor movements. Implemented comprehensive test cases for multi-line editing, error handling, and input/output behavior, and added a shell script to run the test suite with dependencies.

- **Changed: error codes print as `E<category>-<number>`.** `E4005` is now `E4-005`, `E2001` is `E2-001`, and so on. The enum values in C++ are unchanged; only the printed tag is split, by `errorCodeTag()`. The dash keeps a tag unambiguous if a category ever needs two digits (`E10-001`). Capacity within a category is still 999 numbers. 158 test/example files (`.expected_code` files and `note: E####` headers) and all current docs were converted. Entries in this changelog from earlier releases keep the old format, as a record of what was printed then.

- **Fixed: errors inside an f-string `{...}` pointed at the wrong source line.** The expression is tokenized separately, so its positions started over at line 1, column 1, and the source snippet added in the previous release then displayed line 1 of the file for any error inside an f-string. Locations for tokens in the fragment, and for any error thrown while tokenizing or parsing it, are now pinned to the f-string literal, so the snippet shows the line the f-string is on. The caret sits at the start of the literal, not at the exact column inside the braces. Two cases added to `tests/unit/error_snippet_test.cpp`.

- **Fixed: `tests/run.ps1` did not work on Windows PowerShell 5.1.** It used `ProcessStartInfo.ArgumentList`, which does not exist on .NET Framework, so every test failed with a null-method error. Rewritten, and these were fixed on the way: output is decoded as UTF-8 (the OEM code page garbled Korean output and failed every diff); `\r\n` is normalized before comparing; stdin is closed so `input()` sees EOF instead of waiting for the timeout; g++ runs through the same helper rather than `& g++ 2>`, since under `$ErrorActionPreference='Stop'` PowerShell 5.1 turns any compiler warning on stderr into a terminating error, and the build timeout is 600 s instead of 10 s; unit tests link with `-lws2_32` and an 8 MiB stack on Windows, as `Makefile.win` does; the binary is `cuffc.exe` on Windows and `./cuffc` elsewhere, so it also runs under PowerShell 7 on Linux/macOS. Not executed on a real Windows machine (none available here).

- **Release binary is now stripped.** `-s` is added to `Makefile` and `Makefile.win`: 1.18 MB → 670 KB with no change in speed. It is skipped on macOS, where Apple's linker ignores the flag with a warning.

- **Performance: measured, nothing else worth changing.** Against the original engine: `fib(30)`, a 3M-iteration loop, 1M user-function calls, string/list/map work, f-strings and a 66k-line script are all at parity (differences inside run-to-run noise). The only profiler available was `gprof`, and its profile was flat (`evalExpr`, `evalBinaryOp`, scope lookup). Tried and not adopted: profile-guided optimization (0–4%, inside noise, needs a two-step build), `-O2` instead of `-O3` (same), static `libstdc++` (startup 2.2 → 1.7 ms but a 2.4× larger binary), and dropping `-fstack-protector`/`_FORTIFY_SOURCE` (about 0–8%, not worth weakening a sandboxing interpreter). A micro-suite (200k-element sort, `list_unique`, `split` into 150k parts, `replace`/`find`/`count` over 850 KB, a 50k-object JSON round trip, a 50k-key map) found no quadratic behavior.

- **Comments in `engine/` cut from 1,534 lines to 92.** Of 657 comment blocks, about 90 short ones remain: lifetime and ordering invariants, platform quirks (`windef.h` macros, Emscripten's shadow stack, `SIGPIPE`, `pthread_get_stackaddr_np`), stack-safety limits, the reason behind non-obvious checks, and the public `CuffEngine::Options` fields. Longer explanations are in `docs/IMPLEMENTATION_NOTES.md`. Checked mechanically: a string/char-literal-aware scanner found the comments; the preprocessed output of `main.cpp` is identical before and after once whitespace is ignored; every string and char literal in `engine/` is byte-identical; build and suite pass unchanged. `main.cpp`, `wasm/bindings.cpp` and `tests/` were not touched.

- **Docs.** `SPEC.md`: typed parameters (§9), comma-separated `use` (§13), new §14 on the error-code format and categories. `README.md` / `README_ko.md`: the `pure` paragraph still said the restriction covers only the function's own body, which was wrong since the call-graph hardening in the previous release, and is now corrected; typed parameters and the `use` list are documented; the error example shows the caret and the new tag format; the directory tree now lists `dlc/` and `net/`, which were missing. `docs/IMPLEMENTATION_NOTES.md`: new §35–39, plus the tag format in §20 and the f-string fix in §29. `docs/EXTENDING.md`: new §12–14 (parameter syntax, `use` syntax, comment policy). `SECURITY.md`, `tests/README.md` and `examples/README.md` updated; `examples/08_dlc_libraries.cuff` shows both `use` forms.

- Tests: 8 new checks (`typed_parameters`, `use_multiple_dlcs`, and the error cases `parameter_type_mismatch`, `parameter_type_mismatch_async`, `use_multiple_unknown_dlc`, `use_multiple_missing_prefix`, `use_multiple_missing_comma`, `use_multiple_dangling_comma`), and the f-string cases above. The suite is 124 checks, up from 116.

- **Verification.** Clean build, 124/124 passing. Also run clean: AddressSanitizer + UBSan over the whole suite, with a leak check on the new-feature scripts; libstdc++ debug mode (`_GLIBCXX_DEBUG`); `-pedantic -Wall -Wextra -Werror`; each header under `engine/dlc`, `engine/interpreter`, `engine/parser` and `engine/common` compiled standalone. The one known LeakSanitizer finding (the intentionally circular lists in `value_semantics.cuff`) is the same pre-existing one. Not done: nothing here was compiled or run on Windows or macOS, since no such toolchain exists in this environment. The new engine code is standard C++17 with no platform-specific API. `run.ps1` is reviewed by hand only.


---

## v3.1.0 - 2026-10-01

## Description

- **Removed: closures / nested function values.** The nested-function-as-closure feature added in the previous release has been reverted. Implementing capture the only way that didn't require rewriting `Environment`'s stack-allocated lifetime model — by value, once, at definition time — meant a closure over a scalar never accumulates state across separate calls (the textbook "counter closure" returning 1, 2, 3, ... on successive calls did not work; every call returned the same first value), while a closure over a list/map behaved as expected (shared by reference, like an ordinary argument). That asymmetry was judged too confusing for this language's intended audience to justify keeping a half-correct version of the feature. `set func` inside another function's body is once again a hard error (`NestedFunctionNotSupported`, `E4018`), exactly as before closures were introduced. `ValueType::Function`/`Closure` (`Value.h`), `Environment::collectCapturable()`, `callClosure`/`findClosure` (`Interpreter.h`), and the `set func NAME to EXPR` closure-typed-variable syntax are all gone. No other feature from the same release (pure-function hardening, the `change x to global` fix, reserved words as identifiers, the caret marker, `DLC:filesystem`, the DLC naming convention, or the `loop match` removal) is affected.

- **Async: two real bugs fixed, two behaviors locked in with tests — no architectural change.** Two error-hint messages quoted a keyword that doesn't exist in this language: `'set async function NAME(...) do:'` and `'set returnable function'` both said `function` where the actual declaration keyword is `func` (`throwAwaitOnNonAsync`, `throwReturnInVoidFunction`). Fixed. Separately, two behaviors that were already correct but had no regression test now do: a queued task that itself queues another queued task (`A` queues `B` queues `C`) still drains in the order queued (`tests/cases/functions/async_self_queue_chain.cuff`), and an error thrown by a queued task still stops the drain the same way an error mid-script stops synchronous execution — tasks queued after the failing one don't run (`tests/errors/functions/async_error_stops_queue.cuff`). The cooperative, non-concurrent scheduling model itself (documented in the previous release) is unchanged.

- **`engine/interpreter/NativeFunctions.h` split into `engine/dlc/`.** The single 1,748-line file holding every library's implementation is now one file per library — `MathDLC.h`, `StringDLC.h`, `TimeDLC.h`, `RandomDLC.h`, `ListDLC.h`, `MapDLC.h`, `ConvertDLC.h`, `NetworkDLC.h`, `FilesystemDLC.h`, `JsonDLC.h` — plus `DLCCommon.h` for what several of them share (the `expectArgCount`/`expectNumber`/`expectStr`/`expectList`/`expectMap` argument-checking helpers, and the `textutil` UTF-8 namespace). `NativeFunctions.h` is now ~100 lines: the always-on core builtins (`print`/`input`/`type_of`) and `registerDLC()`, the dispatcher every `use DLC:name` calls into. Every new file was verified to compile standalone (one `#include` + an empty `main()` each) rather than silently depending on include order. Pure reorganization — no declaration changed namespace, name, or behavior; full suite passes unchanged before and after.

- **New: `tests/run.ps1`.** A PowerShell equivalent of `tests/run.sh` for running the suite on Windows without WSL or Git Bash — same section headers, same pass/fail summary line, same exit-code convention. Not executed against a real Windows/PowerShell environment during development (none available); reviewed by hand instead, same caveat as the platform notes in the previous release.

- Tests: 2 new cases (`async_self_queue_chain`, and the error case `async_error_stops_queue`); 4 removed (`closures`, `closure_pure_leak`, `closure_call_non_function`, `nested_async_not_supported` — all specific to the now-reverted closure feature, including the one-off `NestedAsyncFunctionNotSupported` error code, which reverts back to the original `NestedFunctionNotSupported` under the same number, `E4018`). Net: 116 checks (previous release's 119, minus 5 closure-only checks — one of the four removed files had covered more than one assertion — plus 2 new async ones).

- **Verification.** Full suite rebuilt clean and passes (116/116) after both the revert and the file split; re-checked under AddressSanitizer + UBSan with the same clean result as the previous release (the one pre-existing, documented exception — intentional circular-structure tests triggering LeakSanitizer — is unchanged and unaffected by anything in this release). `use DLC:math` / `use DLC:string` / `use DLC:convert` together, in one script, was specifically re-tested on a report that it might not work — it does, both before and after this release's changes, so nothing needed fixing there.

---

## v3.0.0 - 2026-09-29

## Description

- **Pure-function hardening: the restriction now propagates through the call graph.** Previously `pure` only checked a function's own body, so `set pure func f() do: g() end` where `g` touches a global was allowed — `f` never touched a global *directly*. `checkPureCallAllowed()` now runs at every call site and rejects a pure caller invoking a non-pure user-defined function or closure, with a new error, `PureFunctionImpureCall` (`E4029`). Native/DLC functions remain exempt (they can't reach a CuffScript global through this route at all). **Behavior change**: `tests/cases/functions/pure_functions.cuff`'s old "pure calling non-pure is fine" example no longer holds; it now lives in `tests/errors/functions/pure_func_call_impure.cuff` as an `E4029` case.

- **Fixed: a real bug in `change x to global`.** `Environment::resolve()` checked whether a name was bridged to global *before* checking for an actual local at each scope level. Once bridged, any later local redeclaration of the same name in that call — most visibly a `loop repeat x to 1 ~ 3` reusing a bridged `x` as its own loop counter — became permanently invisible: every read silently returned the stale global instead of the loop's own value, with no error. Fixed by checking local-first everywhere, matching the "innermost declaration wins" rule the rest of the language already follows. Same bug also affected the `pure` global-access check, which could previously misreport a shadowed local as forbidden global access.

- **Reserved words can now be used as identifiers.** `add`, `count`, `find`, `split`, `replace`, `match`, `in`, `by`, `not`, `global` can now be used as variable, function, parameter, and loop-variable names, and read back in expressions. `match`/`find`/`replace`/`split`/`count` (which have their own expression syntax) use one token of lookahead to tell "the construct" from "just a name" apart, without breaking the ability to call or index something with one of those names.

- **New: caret (`^`) marker in error messages.** Errors now show the source line with a `^` under the exact column (codepoint-aligned, so multibyte UTF-8 text earlier on the line — Korean, emoji, ... — doesn't throw off the alignment).

- **New: `DLC:filesystem`.** Real local file access: `file_exist`, `file_size`, `file_read`, `file_readlines`, `file_write`, `file_add`, `file_remove`. Every path is confined to the exact same sandbox root `use ... from` module imports already use — an absolute path or a `../`-escape is rejected with a new error, `FilesystemAccessDenied` (`E5008`), before touching the filesystem. Symlinks pointing outside the root are also rejected (verified by hand). New host controls, mirroring `DLC:network`'s existing shape: `CuffEngine::Options::filesystemEnabled` / `--no-filesystem`. See `SECURITY.md`.

- **DLC function naming convention: `library_verb`.** Every DLC function name now carries its library as a prefix — `sqrt` → `math_sqrt`, `upper` → `str_upper`, `sort` → `list_sort`, `get`/`post` → `network_get`/`network_post`, and so on — so a script can tell which library a call came from without cross-referencing every `use` line, and two libraries can no longer silently shadow each other's bare names in the shared native-function table. Exceptions: `length`/`contains`/`index_of` (intentionally polymorphic across str/list/map) and `to_json`/`from_json`/`to_number`/`to_str`/`to_boolean` (already self-describing). **This is a breaking rename** — every example, test, and doc in this repository was updated; external scripts need the same mechanical rename per function (full mapping in `docs/IMPLEMENTATION_NOTES.md` §9/§31).

- **`loop match` removed.** It was implemented identically to `loop while` (same condition-recheck-every-iteration code path, same parsing) — a complete, confusing duplicate with no functional difference and no use anywhere in this repository. `loop while [condition] do: ... end` covers the same case. `LoopStmt::LoopKind` now has just `Repeat`/`While`.

- **New: nested functions / closures.** `set func` inside another function's body no longer errors — it creates a closure: a first-class value that can be assigned to a variable (`set func NAME to EXPR`, a new type-keyword use), passed as an argument, returned, and called by name, including recursively. Capture is **by value, once, at definition time** — not shared upvalues: a captured number/str/boolean is independent from that point on (a closure does *not* accumulate state across separate calls — the classic "counter closure" pattern does not work here), while a captured list/map is still shared by reference, exactly like an ordinary function argument. A closure created inside a `pure` function is automatically forced pure regardless of its own `pure` keyword, closing the same escape hatch the call-graph hardening above closes for named functions. Top-level function declarations are unaffected (still not values, still the fast named registry). Nested `async` functions are explicitly rejected for now with a clear error (`NestedAsyncFunctionNotSupported`, reusing error code `E4018`) rather than silently running wrong or dropping their capture. Calling something that isn't a function now says so specifically (`'x' is a number, not a function`) instead of a generic "undefined function".

- **Async concurrency: reasoned decision not to add OS threads.** Evaluated a full design (GIL-style lock + worker-thread pool, releasing the lock only around a queued task's blocking network I/O, with per-call-stack state made thread-local so concurrently-running tasks can't corrupt each other's bookkeeping) and chose not to ship it. Genuine concurrent execution needs either OS threads or turning the evaluator into a resumable state machine; the rewrite is out of scope, and the threading approach is a permanent complexity and correctness tax on every future change to the interpreter, for a feature (overlapping network I/O) most scripts will never exercise. No code changed for this item — `f()` on an `async` function still queues it for after the top-level script's synchronous code finishes (strict FIFO order, self-queued tasks included); `await f()` still runs it immediately and synchronously. This is cooperative scheduling, not concurrency, and is now documented as such.

- Added error codes: `E4029` (`PureFunctionImpureCall`), `E5008` (`FilesystemAccessDenied`). Reused (repurposed, previously unused after the closures change): `E4018`, now `NestedAsyncFunctionNotSupported` instead of the old blanket `NestedFunctionNotSupported`.

- **Fixed: a flaky test-runner bug, unrelated to the engine.** `tests/run.sh`'s error-code check piped a captured error message into `grep -q` under `bash -o pipefail`; `grep -q` exits at its first match, which can make the upstream `echo` die of `SIGPIPE` — pipefail then reports the whole pipeline as failed even though the message matched. Measured at roughly 1 false failure in 1,500 runs on a ~450-byte message, worse on longer ones. Switched to a here-string (`grep -q "..." <<<"$actual"`), which has no pipe to race; confirmed at 0 failures in 6,000 stress-runs of the old failure pattern.

- Tests: 4 new script cases (`closures`, `dlc_filesystem`, `global_bridge_shadowing`, `reserved_words_as_identifiers`), 7 new error cases, and a new C++ unit test file (`error_snippet_test.cpp`, 3 checks for the caret marker). The suite now has 119 checks (was 106).

- **Verification.** Full suite passes clean under AddressSanitizer + UBSan, with one caveat: `tests/cases/values/value_semantics.cuff` intentionally builds circular list/map structures (`add a to a`), and `shared_ptr` reference cycles never reach a zero refcount, so LeakSanitizer correctly flags them — this is a pre-existing architectural tradeoff (predates this change; the same construct leaked before it too), not a new bug, and every other script in the suite is leak-clean including all new closure and filesystem code (closure self-recursion in particular was specifically checked, since it could easily have introduced its own reference cycle — it doesn't). Also run clean: `-pedantic`, and libstdc++'s debug-iterator mode (`_GLIBCXX_DEBUG`). One real, if minor, regression was caught and fixed during ASan verification: identifier-token handling inlined into the parser's hot recursive-descent path enlarged that function's stack frame enough to measurably reduce how deeply `((((...))))`-style nesting could go before the existing stack-depth guard trips (462 vs. 483 levels under ASan's larger frames) — moved into a dedicated `noinline` helper, which recovered it (506 vs. 483, so no worse than before, if anything slightly better from the refactor). Windows: not cross-compiled this round (no `mingw-w64` toolchain available in this environment); the new code is all standard C++17 + `<filesystem>` (already an existing, working dependency in this codebase's module-loader), introduces no new platform-specific APIs, and follows the same patterns as the existing, already-Windows-tested code — reviewed by hand rather than compiled. macOS: not cross-compiled or reviewed against real Windows/macOS toolchains either — same caveat as prior releases' entries for this project.

---

## v2.0.0 - 2026-09-25

## Description

- **Nesting depth ceiling raised to 512** (from 256, introduced in v1.6.0). Scoped specifically to source-level nesting — parentheses, list/map literals, `if`/`loop`/`or_else` blocks — not the string/collection/size limits from the previous release, which are unchanged. Raising the counter alone would have been unsafe on a small stack: measured empirically, 512 levels of nested parentheses can need over 1 MiB of native stack, more than Windows' 1 MiB default thread stack, since the parser recurses on the real C++ stack. The parser now also carries a stack-pointer safety net (primed fresh at the start of every parse, including a module's own parse) mirroring the interpreter's existing one, so it fails cleanly with the same `E2008` instead of crashing on a small stack, on any platform. `availableStackBytes()` (the real-stack-size query this relies on) is now implemented on Windows and macOS as well as Linux, not just Linux — a general robustness improvement, not just a v1.7.0 side effect.

- **New: `constant list` — a read-only, Python-tuple-style list.** `set constant list NAME to [...]` freezes a list: adding, removing, or index-assigning into it is a runtime error (`ConstantReassignment`), and — unlike a naive implementation — this can't be bypassed by assigning it to another variable or passing it into a function, since the immutability lives on the list value itself, not on one variable's name. Declaring one always makes an independent copy first, so `set constant list A to existing_list` freezes only `A`, never `existing_list`. Matches Python tuples exactly in one respect worth knowing: it's *shallow* — a plain list or map found inside a frozen one is still fully mutable through its own reference. No new value type was added; `list` gained one internal flag. `constant` continues to require ALL-CAPS names for every type, as before; `constant map` was not added.

- **Keyword: `function` → `func`.** A straight rename, not an alias — `set function x() do:` no longer parses; it's `set func x() do:` now. Every script in this repository (examples, tests, docs) was updated; existing external scripts need the same one-word find-and-replace.

- **New: `pure` functions — no global-scope access.** `set pure func f() do: ... end` (freely combinable with `returnable`/`async` in any order). A `pure` function's body cannot read or write a top-level global variable — including via the `change x to global` bridge — and fails immediately with a new error, `PureFunctionGlobalAccess` (`E4027`), that names the variable and reminds you removing `pure` is the fix. The restriction is on that function's own body only: a `pure` function calling a non-`pure` one is fine, and the callee's own purity governs its own body, the same per-call scoping `returnable` and `async` already had.

- **New: `DLC:network` — real HTTP (not a stub anymore).** `get(url)` and `post(url, body[, content_type])`, returning `{"status", "ok", "body"}`. A from-scratch, dependency-free HTTP/1.1 client (POSIX sockets on Linux/macOS, Winsock2 on Windows) handling chunked encoding, `Content-Length` framing, and redirects. Plain HTTP only — `https://` fails with a clear error rather than silently talking plaintext to an HTTPS port. Connection/DNS/timeout failures raise `NetworkRequestFailed` (`E4028`), catchable with `or_else` like any other runtime error. **Security-relevant defaults, please read `SECURITY.md`'s new "DLC:network" section before deploying:** network access is *on* by default (unlike the module sandbox); every request is checked against loopback/private/link-local addresses (including `169.254.169.254`, the common cloud-metadata address) and blocked unless explicitly widened. New: `CuffEngine::Options::networkEnabled` / `--no-network` (turn `DLC:network` off entirely — do this before hosting untrusted scripts) and `allowPrivateNetworkTargets` / `--allow-private-network` (widen the address check). Response size, connect timeout, total timeout, and redirect count are all capped (`engine/common/Limits.h`).

- **Windows build fix (found via this release's new mingw-w64 cross-compile check — see Verification below).** `<windows.h>` `#define`s `TRUE`, `FALSE`, and `IN` as plain macros, which was silently corrupting `TokenType::TRUE`/`FALSE`/`IN` wherever the stack-introspection header was included first, breaking the Windows build outright. Fixed with `WIN32_LEAN_AND_MEAN`/`NOMINMAX` and targeted `#undef`s. This means the Windows build had not actually been verified against a real toolchain before now.

- **Performance.** Two changes, kept because both are measured improvements with no downside: dispatch in the interpreter's hot paths uses `std::get_if` instead of `std::get` (skips exception-handling machinery the kind-check already makes unnecessary), and function calls now recycle their argument vector and the callee's local-variable storage across calls instead of allocating fresh each time. Net effect is modest — recursive/call-heavy code is about 7% faster; pure arithmetic loops (no allocations to begin with) are unchanged. In the interest of not overclaiming: two more aggressive ideas (non-atomic reference counting; broader allocation pooling) were built and benchmarked, then **not** kept, because on this toolchain (glibc 2.39) both turned out to duplicate optimizations glibc already does transparently (single-threaded `shared_ptr` is already non-atomic in practice; the allocator's per-thread cache already does the pooling). A tree-walking evaluator's per-node cost was already close to its practical floor after v1.6.0; going further would mean the bytecode VM this project is deliberately deferring, not a tuning pass.

- Added error codes: `E4027` (`PureFunctionGlobalAccess`), `E4028` (`NetworkRequestFailed`).

- Tests: 12 new checks added directly to `tests/unit/limits_test.cpp` (the raised depth ceiling, both at and near the new ceiling), 2 new script cases (`pure_functions`, `constant_list_tuple`) and 10 new error cases (constant-list mutation via direct name/index/alias/argument, `pure` read/write violations, and `DLC:network`'s SSRF/HTTPS/malformed-URL/disabled-network error paths). `tests/run.sh` gained support for a per-test `.args` file (extra CLI flags), used by the network-disabled test. The suite now has 106 checks (was 94). `DLC:network`'s success paths (GET, POST, redirects, chunked decoding, JSON round-trip) were verified manually against a local test server, including under AddressSanitizer + UBSan, but aren't part of the automated suite, which shouldn't depend on live network access.

- **Verification.** Full suite + a battery of hostile/stress scripts run clean under AddressSanitizer + UBSan (176 files, 0 findings), including the new socket-handling code. Windows: this release added a real `x86_64-w64-mingw32-g++` cross-compile check (previously the Windows build was never actually compiled), which is how the macro-collision bug above was caught; the cross-compile is clean, but running the resulting binary could not be verified in this environment (no working Windows/Wine runtime available) — compilation only. macOS: not cross-compiled (no toolchain available here); the new platform-specific code follows the same POSIX APIs already used on Linux, with the two known Linux/macOS differences (`SO_NOSIGPIPE` vs `MSG_NOSIGNAL`, and `pthread_get_stackaddr_np`/`pthread_get_stacksize_np` vs `pthread_getattr_np`) handled explicitly, but this is unverified by actual compilation or execution.


---

## v1.6.0 - 2026-09-21

## Description

- **Fixed: deeply nested input could crash the process.** Nested parentheses, lists, maps, unary chains (`----1`, `!!!!true`), `if`/`loop`/`or_else` blocks, `await` chains, index chains and f-string expressions recursed on the native stack with no bound, so a hostile (or generated) script killed the process with a segfault. Parser recursion is now counted across every sub-parser, including the nested parser used for f-string expressions, and fails with the new `E2008` beyond 256 levels. Left-associative chains that the parser builds iteratively (`1+1+1+...`, `a[1][1]...`) are bounded by an AST height computed as each node is built (10,000). Source over 16 MiB is rejected with `E2009`. A number literal too large for a double is now a clean `E1003` instead of `Internal error: stod`.

- **Fixed: runtime stack exhaustion.** The 1,000-call limit did not protect functions whose bodies nest blocks: 40 nested `if`s inside a function recursing 990 deep segfaulted. The evaluator now compares the real stack pointer against a budget derived from the actual stack size and raises the catchable `E4017` (the same code as the call-depth limit) before it can overflow. Regex matching honors a hard floor below that budget and fails with `E3103` instead of overflowing on small stacks. Programs that ran before still run: a 990-deep recursion with six nested blocks per call and 10M-element lists work as before.

- **Fixed: circular and very deep values crashed.** `add a to a` followed by `print(a)`, `a is b` or `to_json(a)` recursed forever, and destroying a deeply nested list recursed once per level. Nested lists/maps are now destroyed iteratively; `is` compares iteratively (any depth, and circular structures of the same shape compare equal); printing marks cycles as `[...]`/`{...}` and stops at depth 1,000; `to_json` reports `E4025` instead of overflowing.

- **Regex hardening.** Group nesting is capped at 64 (`E3011`), quantifier counts at 100,000 (`E3004`; a huge count used to escape as `Internal error: stoi`), patterns at 64 KiB, and the compile cache at 512 entries. Every find/replace/split/count now has an overall time allowance (5 s plus 2 s per MiB of input) on top of the existing per-attempt limits, `replace` cannot build a result beyond the string limit, and `find ... g` no longer materializes capture groups for every match.

- **Size limits.** Strings are capped at 128 MiB and lists/maps at 32M items (`E4026`), checked where they can grow (`+`, f-strings, `join`, `repeat_str`, padding, `range`, `flatten`, `merge`, regex results, the async task queue). Running out of memory anyway is reported as `E6003` instead of terminating the process. All limits are in `engine/common/Limits.h`.

- **New opt-in execution budget.** `--max-steps <n>` (loop iterations + function calls) and `--timeout <ms>`, also available as `CuffEngine::Options`. Off by default. They raise `E6001`/`E6002`, a new 6000 "Resource" range that `or_else` deliberately cannot catch.

- **Module sandbox (behavior change).** `use name from path` may only load files inside the script's directory, or inside `--root <dir>` / `Options::rootDir`. Absolute paths and paths that resolve outside the root (`..`, or a symlink pointing out) fail with `E5006`; oversized or too deeply nested imports fail with `E5007`. Error messages show the path as written instead of the host's absolute path. A failed import no longer marks the module as loaded, and a module's AST now outlives a failure in its body, so functions it registered can no longer dangle. Scripts that import from a parent directory need `--root`.

- **New built-ins.** `type_of` (always available). `DLC:math`: `mod` (floored), `clamp`, `sign`, `trunc`, `log`, `log2`, `log10`, `exp`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `pi`, `e`, and `round(x, digits)`. `DLC:string`: `trim_start`, `trim_end`, `index_of`, `repeat_str`, `pad_left`, `pad_right`, `char_code`, `from_char_code`. `DLC:list`: `sum`, `average`, `flatten`, `range`. `DLC:random`: `random_seed`, `choice`, `shuffle`. New `DLC:map`: `keys`, `values`, `has_key`, `entries`, `merge` (maps previously had no way to enumerate their keys). `length`, `contains` and `index_of` work on strings, lists and maps. `min`/`max` accept a single list.

- **Hardened built-ins (behavior changes).** `sort`, `min`, `max` and `clamp` reject NaN (sorting a list containing NaN was undefined behavior). `pow` reports domain errors and results too large to represent (previously `Infinity`/`NaN`); `log`, `asin`, `acos` and `mod` reject out-of-domain input. `to_number` accepts only plain decimal text: `"nan"`, `"inf"`, hex floats and trailing garbage are now `E4025`. Whole-number arguments and indices are range-checked to +/-2^53 (an index like `1e30` used to be undefined behavior; `random_int` used a 32-bit `long` under WebAssembly). `unique` is O(n) for numbers and strings. `upper`/`lower` map Latin, Greek and Cyrillic letters, not just ASCII. `await` now resolves a name the same way a plain call does (user function first).

- **Performance.** Strings are now immutable and shared: reading a variable or passing a string never copies its text, literals are built once at parse time, and ASCII-ness, codepoint count and a codepoint cursor are cached. Reading a 1 MB string variable 20,000 times: 19.7 s → 6 ms. A 20,000-character `s[i]` loop: 0.55 s → 12 ms. Declaring 20,000 globals: 3.8 s → ~0.1 s (the scope index is now maintained incrementally instead of rebuilt). Native and user functions are looked up by interned id, and cold error paths are out of line, which shrinks the stack used per call by about a quarter. Tokens are moved rather than copied between pipeline stages. Raw arithmetic speed (`fib(27)`, tight loops) is unchanged; the bytecode VM remains deferred (see section 21 of `docs/IMPLEMENTATION_NOTES.md`).

- Added error codes: `E1003` now covers oversized number literals; new `E2008`, `E2009`, `E3011`, `E4026`, `E5006`, `E5007`, `E6001`, `E6002`, `E6003`. `main.cpp` no longer syncs iostreams with stdio.

- Tests: new `tests/unit/limits_test.cpp` (45 checks: hostile nesting, cycles, size and step/time limits, module sandbox, and large legitimate inputs that must keep working), 6 new script cases (`builtins_*`, `strings_utf8_access`, `value_semantics`) and 21 new error cases. The suite now has 94 checks (was 66). Also run clean under AddressSanitizer + UBSan.

- Docs: `docs/IMPLEMENTATION_NOTES.md` sections 22 (limits and recursion safety), 23 (module sandbox) and 24 (built-ins and performance); `SECURITY.md` gained a "Running untrusted scripts" section; READMEs list the new CLI options and `DLC:map`. `Makefile.win` now links with an 8 MiB stack.


---

## v1.5.0 - 2026-09-19

## Description

- **Operators are now enums instead of strings.** `BinaryOp`/`UnaryOp` stored the operator as a `std::string` and the interpreter
  dispatched through an `if (op == "is") ... else if (op == "+")` chain. Profiling showed this cost **16.2 million string comparisons** on a 635k-call benchmark — about 25 per call, the largest single cost in the engine. Now a `switch` over `BinOp`/`UnOp` assigned at parse time. `fib(27)`: 0.241s → 0.149s.

- **Variable and function names are interned to integer IDs** (`engine/common/NameInterner.h`), so scope lookups compare `uint32_t`s
  over a contiguous vector instead of strings. A 400-global lookup benchmark went 0.059s → 0.027s. Names are still stored alongside for error messages.

- **Interpreter scope-storage optimization.** Profiling showed parameter binding dominated call cost (~60ns per parameter, 72% of a
  3-argument call) because each one was an `unordered_map` insert: a hash plus a node allocation. Scopes are small in practice, so `Environment` now stores variables in a contiguous vector with linear lookup — one allocation per scope instead of one per variable — falling back to a lazily-built index once a scope exceeds 16 entries, which keeps large global scopes fast. Measured: 0-argument call overhead 72ns → 32ns, 3-argument 252ns → 164ns.

- Decided _against_ the larger slot-resolution refactor (pre-resolving every variable to an array index at parse time) and a bytecode VM
  for now. The measurements above captured most of the available win for a fraction of the risk, and the engine is now in the same performance range as CPython on call-heavy code. See `docs/IMPLEMENTATION_NOTES.md` section 21 for details.

- Net effect of optimizations this release: `fib(27)` 0.32s → 0.140s (~56% faster), a 2M-iteration loop 0.287s → 0.173s, 3-argument call
  overhead 252ns → ~145ns.

- Added `DLC:json` (`to_json`, `from_json`). Object/array/string/number/true/false/null map onto map/list/str/number/boolean/empty.
  `to_json(value, indent)` pretty-prints. The parser is strict per RFC 8259 — trailing commas, single quotes, unquoted keys, leading zeros, `NaN`/`Infinity`, and trailing content are rejected — and decodes `\uXXXX` escapes including surrogate pairs. See `docs/IMPLEMENTATION_NOTES.md` section 19.

- **Error-code audit and normalization.** `ArgumentError` (E4010 `ArgumentCountMismatch`) was being used both for wrong argument
  _counts_ and for bad argument _values_ (`sqrt(-1)`, `to_number("abc")`, malformed JSON). Added `ValueError` / `InvalidArgumentValue` (E4025) and rerouted the six value-problem sites to it. Also normalized message capitalization across every throw site: all messages now start lowercase, since they're always printed after a `...at line N, column M: ` prefix.

- **The regex matcher is now codepoint-based instead of byte-based.** `[any]` matches one character rather than one byte
  (`"안녕하세요" is "[any]5"` is now true, previously false); literal non-ASCII characters in a pattern compile to a single multi-byte literal node; negated sets (`[!num]`) match non-ASCII codepoints; `search()` only starts attempts on codepoint boundaries and `[one:...]` alternatives must end on one. `[edge]` treats non-ASCII letters as word characters, per REGEX.md section 17. `[let]`/`[str]`/`[word]`/`[num]`/`[hex]` stay ASCII-only per spec. See `docs/IMPLEMENTATION_NOTES.md` section 17.

- **Fractional indices and range bounds are now a runtime error** (`FractionalIndex`, E4024) instead of being silently rounded. Applies
  to `list[i]`, `str[i]`, slices, and `loop repeat` bounds. Whole-valued doubles (`2.0`, `6 / 2`) still work.

- Moved `Utf8.h` from `engine/interpreter/` to `engine/common/`,
  since the regex engine now uses it too.

- Added `tests/unit/` for standalone C++ unit tests, and moved the regex engine's own test suite there (78 cases, including new Unicode ones).
  `tests/run.sh` now builds and runs it first.

- Expanded integration tests: added `tests/cases/libraries/json.cuff` (plus 7 error cases), `tests/cases/text/regex_unicode.cuff`,
  `tests/cases/values/whole_number_indices.cuff`, and 3 fractional-index error cases. All 66 script tests and 78 regex unit tests pass unchanged.

---

## v1.4.0 - 2026-09-18

## Description

- Added an automated regression test suite (`tests/`, `bash tests/run.sh`): `tests/cases/`
  (exact output diff), `tests/errors/` (must fail with a specific error code), plus the
  existing `examples/`/`examples/error_cases/` are now checked the same way instead of only
  by hand. Wired into CI (`.github/workflows/build-and-test.yaml`).

- **Fixed a real crash (SIGSEGV) in the regex matcher**: a pattern with deep linear recursion
  (e.g. `[any]+` against a ~20k+ character string) overflowed the real C++ stack before the
  matcher's own recursion-depth guard could throw its safety exception — the guard's limit
  (20,000) was measured, empirically, to be _higher_ than where the actual crash occurs on an
  8MB stack (~19,500). Lowered the default depth limit to 3,000 (a large margin below the
  observed crash point) and verified no crash from 100 to 1,000,000 characters. Found by the
  new test suite.

- Found and documented (not yet fixed) that names using certain keywords — `add`, `count`,
  `find`, `split`, `replace`, `match`, `in`, `by`, `not`, `global`, etc. — can't be used as
  variable or function names anywhere (`set number add to 5` fails to parse). Same root cause
  as the `DLC:list` import-parsing bug fixed earlier, but spread across every place an
  identifier is declared. See `docs/IMPLEMENTATION_NOTES.md` section 16.

- Fixed `examples/06_error_recovery.cuff`, which incorrectly demonstrated `or_else` "catching"
  a `find` that simply returns `empty` on no match (not an exception) — added the correct
  `is empty` check alongside a genuine or_else-recoverable example (out-of-range index).

---

## v1.3.0 - 2026-09-15

## Description

- **String indexing/slicing/`length()` are now UTF-8 codepoint-based**, not byte-based.
  Previously `"안녕하세요"[1]` sliced into the middle of a multi-byte UTF-8 sequence and
  produced corrupted output — any non-ASCII string indexing was broken. Fixed via a small
  UTF-8 boundary scanner (`engine/interpreter/Utf8.h`); `contains`/`starts_with`/`ends_with`/
  `+` were already byte-safe (UTF-8 is self-synchronizing) and needed no change. The regex
  engine remains byte-oriented by design/scope — see `docs/IMPLEMENTATION_NOTES.md` sections
  14-15 for the exact boundaries and reasoning.

- `to_number`/`to_str`/`to_boolean` are now core builtins — no `use DLC:convert` needed.
  `use DLC:convert` still works (harmlessly re-registers the same functions).

- Fixed the Makefile using Windows-only batch syntax (`@if exist ... del`) for `clean`/`wasm`,
  which failed with a shell syntax error on Linux/macOS (and in CI). Restored portable
  `rm -f`/`mkdir -p`. Also fixed `wasm-clean` deleting the whole `npm/dist/` directory,
  including the hand-written `cuffscript.d.ts`, instead of just the compiled outputs.

- Restored `docs/EXTENDING.md`, which the changelog referenced but was missing from the repo.

---

## v1.2.1 - 2026-09-12

## Description

- Add npm package for web IDE

---

## v1.2.0 - 2026-09-09

## Description

- **Performance**: replaced the exception-based `return`/`stop` control-flow implementation
  with an explicit `ExecOutcome` value threaded through `execStatement`/`execBlock`/`execIf`/
  `execLoop` (`engine/interpreter/Signals.h`). C++ exceptions are reserved for genuine
  `CuffError` conditions again. Measured effect: a `fib(27)` recursion benchmark (~635k
  function calls) went from 2.75s to 0.26s (~10.7x). This also fixed two real bugs the
  exception-based version had: `stop` used inside a function with no loop of its own used to
  leak through the function-call boundary and terminate whatever loop was active in the
  _caller_; and `return`/`stop` used at the top level (outside any function/loop) used to
  crash the whole process with an uncaught exception. Both are now clean, catchable
  `CuffRuntimeError`s (`StopOutsideLoop`, `ReturnOutsideFunction`).

- **Async**: calling an `async` function _without_ `await` no longer runs it immediately —
  it's queued and runs once the entire top-level script's synchronous code has finished,
  in the order it was queued (FIFO). `await` is unchanged (still runs immediately and
  returns the value). This is cooperative, single-threaded deferral — not real concurrency —
  chosen for safety (the interpreter's shared state isn't thread-safe). See
  `docs/IMPLEMENTATION_NOTES.md` section 1 and `examples/10_async_ordering.cuff`.

- **DLC libraries**: added `DLC:list` (`sort`, `reverse`, `join`, `unique` — all
  non-mutating) and `DLC:convert` (`to_number`, `to_str`, `to_boolean`).

- Fixed a parser bug uncovered while adding `DLC:list`: `use DLC:<name>`/`use <name> from
...` only accepted an `IDENTIFIER` token for the name, so any name colliding with a
  reserved word (like `list`) failed to parse at all. `ImportParser` now accepts any
  word-shaped token (identifier or keyword) as a name.

- Minor interpreter micro-optimizations: `Environment` pre-sizes its variable table for a
  function call's known parameter count, and arguments are moved rather than copied into
  parameter bindings.

- Added `examples/10_async_ordering.cuff` and expanded `examples/08_dlc_libraries.cuff` to
  cover the new libraries.

---

## v1.1.0 - 2026-09-08

## Description

- Make `IMPLEMENTATION_NOTES.md` for language growth.

---

## v1.0.0 - 2026-09-08

## Description

- Implemented a full tree-walking interpreter (`engine/interpreter/`): Value/Environment
  model, Python-style function-level scoping with explicit `change x to global` bridging,
  1-based indexing/slicing with negative-index support, collections (`add`/`remove`/`replace`/
  indexed `change`, insertion-ordered maps), functions (`returnable`/`async` in any
  combination), `or_else` error recovery, and `use`/`from`/`DLC:*` module loading.

- Implemented CuffScript's custom pattern-matching engine from scratch (`engine/regex/`):
  a dedicated compiler + backtracking matcher for the full `docs/REGEX.md` dialect
  (character classes, presets, `[one:...]`, named/numbered captures, quantifiers including
  `N~M` ranges and lazy variants, anchors, flags), wired into `is`/`IS`, `match ... from`,
  `find ... from`, `replace ... in ... to`, `split ... by`, and `count ... in` — including a
  step-count + time-limit safety guard against catastrophic backtracking.

- Introduced a systematic, extensible error hierarchy (`engine/common/ErrorCodes.h`,
  `engine/common/CuffError.h`): every error carries a stable numeric code, category,
  location, message, and optional hint, and is marked recoverable/non-recoverable so
  `or_else` catches exactly the right things.

- `./cuffc program.cuff` now runs the program by default; `--ast` reproduces the previous
  tokens/AST-dump behavior for engine development.

- Fixed several defects that prevented the previously-committed engine from compiling or
  running at all (broken relative includes, a use-before-complete-type cycle between the
  statement/expression sub-parsers, a real dangling-copy bug in `await` parsing, a missing
  `-Wunused-variable`), added single-quoted string literals (needed for map/match key access
  inside f-strings per `docs/REGEX.md`), fixed f-string `{{`/`}}` escaping and nested-brace
  handling, and corrected `!` to bind looser than comparison (`!lvl is MAX_LEVEL` now means
  `!(lvl is MAX_LEVEL)`, matching the spec's own examples).

- Added `docs/IMPLEMENTATION_NOTES.md` documenting every place the language spec leaves
  runtime behavior unspecified and the choice this engine makes there (async model, DLC
  function list, module-merge semantics, etc.), and `docs/EXTENDING.md` as a guide for
  adding new builtins/DLC libraries/statements/expressions.

---

## v0.1.0 - 2026-09-05

## Description

- Define initial grammar rules
- Set up basic engine skeleton and directory structure
- Add README and initial documentation

---
