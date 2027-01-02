# Design notes

The decisions that shape CuffScript and its engine, with the reason for each. What the language does is in the
[language reference](../reference/language.md), and how the engine does it is in the other pages of this folder; this page says why it is so
and not otherwise. It holds only decisions that are in force. When one changes, its text here is replaced.

A number in brackets, such as [40], is an item of the [archive](design-notes-archive.md), where the decision was first recorded with its
measurements and the alternatives that were tried.

## The language

### Values and names

- **Functions are not values, and there are no closures.** Version 3.0.0 had them, capturing by value, and the classic counter did not count. A
  feature that works halfway does not fit a language for beginners, and the full one needs scopes that outlive their calls. [12]
- **Lists, maps and objects are shared when assigned; everything else is a value.** `copy` copies one level, because the language has no way to say how
  deep a copy should go. [11, 55]
- **Text is measured in code points.** Bytes would cut a Hangul syllable in two, and grapheme clusters need tables that change with every Unicode
  version. Only `DLC:hash` and `DLC:pack`, which are defined on bytes, count bytes. [14, 17]
- **A position or a range bound must be a whole number.** `list[2.5]` nearly always means that the calculation is wrong; rounding it would hide the
  mistake behind a plausible answer. [18]
- **A number is always finite.** An operator, a library function or a host whose result is not gets an error where it happens. An infinity
  would travel on and turn into "not a number" far from the mistake, and a program has no use for it that an error does not serve better. [95]
- **Every name is bound in one form, `TYPE NAME`, and stored into in one form, `PLACE = value`.** 4.x had a spelling for each place a name can be
  bound. Each was small, and the sum was a language learnt a form at a time. [62]
- **A variable keeps its type, and `any` is the only way out.** No unions, nullable types or generics: each is a concept to learn for
  a problem that `any` already solves. `empty` is a type of its own, so that a `number` can be trusted to hold a number. [63]
- **A name is declared once in a function, checked in the text.** A second declaration is most likely a typo. Block scopes would prevent it too, at
  the price of a second set of scope rules. [64]
- **A function sees a global only after `global NAME`.** Reading one without it would make the line pointless for writing. [40]
- **A module has the variables of its top level to itself.** `global` means the file that the function is written in, whoever calls it, so a module does the same whether it is run or used, and no name of it can meet one of the program. [104]
- **A variable of a module is read as `module.name`, and a function is called without a prefix.** Functions and classes belong to the whole program, so a prefix would be a second way to write a call. [104]
- **From outside, a variable of a module can only be read.** What may be changed from everywhere cannot be relied on inside, and a function of the module can allow as much as it wants. [104]
- **In one function a name is a module that is read or a variable, never both.** `price.rate` could be either, and a choice would be made in silence and wrong for somebody. In a `with` block the member comes first, as it does for every name. [104]
- **A module that fails can be loaded again, and keeps no name for itself.** Its functions and classes give way to those that are declared next, so a program can try once more or take another file. What already refers to them, an object or a running call, keeps them. [105]
- **The program's own file is a module like any other, and is not run twice.** A module that uses it would otherwise make a second copy of its variables and hand the program's functions over to that. [104]

- **The type a function returns stands before its name,** as every type stands before the name it is about. An arrow or a second colon would be a new
  frame for the same thing. It can be left out, as `any` can be written, because most small functions gain nothing by it. [100]
- **A program is looked through before it runs, and only what is certain is reported.** A check that is sometimes wrong gets switched off, and one that is off by default finds
  nothing for a beginner. A type that is not known is every type, so there is no annotation to write for the check's sake. [100]

### Operators and statements

- **Names in brackets are declarations,** each with its type, so a list is taken apart in words that are known already: `[number a, number b] = f()`. The brackets take the place of one variable wherever a list or a loop gives the value, and always make new names. The count has to fit, since a list that is longer than expected is most often a mistake. [103]
- **`place += value` is `place = place + (value)` with the place looked up once.** It brings no rule of its own: types, errors and sharing are those of the long form. `++` would be a second way to write `+= 1`, and `%=` and `**=` are rare enough to be written out. [103]
- **A step says which way a range counts.** Without one, `3 ~ 1` counts down, which is pleasant for a countdown and a trap for `1 ~ length(xs)`. A step that also decides the direction leaves the short form as it was and gives the other case a form that can be empty. [102]
- **`is` compares, `matches` tests a pattern, `=` stores.** Each has one meaning. In 3.x `is` became a pattern test depending on what the text held.
  There is no `==`, since two spellings of one operator only raise the question of which is right. [44, 54]
- **`and` and `or` give a boolean,** not one of their operands. Choosing a fallback value is what `or_else` is for. [44]
- **`%` takes the sign of the divisor,** as `math_mod` does: the two must not differ, and it suits 1-based indexes that wrap around. [44]
- **`loop each` walks a snapshot,** so a body that changes the list cannot disturb the loop. [58]
- **A default argument is evaluated at each call.** Evaluating it once would share one list between calls. [58]
- **Inside brackets a line break is a space,** and the indentation after it means nothing. The tokenizer applies the rule, so it holds for every
  bracket there is and for those still to come. [95]
- **A construct is a header and a body in one frame, `HEADER do: BODY end`.** It defines its header; `do:`, the body, `end` and their errors
  are shared. Where a family has members, a word names the member (`loop KIND ...`) and only what follows it differs. A header is made of
  parts that exist: a declaration, an expression, a place. A frame is made when a second construct needs it, not before. [62, 95]
- **A spelling that was removed is an error with a hint.** The worst result of a change of syntax is an old program that still runs and does
  something else. [56]

### Patterns

- **Patterns use words (`[num]`, `[start]`) and are values of their own type.** The literal is raw, so nothing is escaped twice. `.` is an ordinary
  character, because `[any]` already says "any character". [2, 54]
- **A run of digits is a count only after something that consumes characters:** `"v2"` is a `v` and a `2`. [40]
- **A set holds characters, not bytes.** Its ASCII members are a table of bytes and the others ranges of code points, so `[가-힣]`
  means what it says, and a set of English letters costs one table look-up. [92]
- **Matching has a budget of steps, time and depth,** so a pattern that backtracks badly ends with an error that can be caught. [10]
- **A place the rest of a pattern has failed from is not tried again,** outside a repeated group. A pattern has no back-references, so
  nothing else decides it, and a line read with one capture after another costs the size of the pattern times its length instead
  of every way of dividing it. A repeated group is left out because each time round is a different place. The record of those places is made
  as soon as the steps taken cost more than making it. [90, 105]
- **With `i`, a negated set leaves out both cases of a letter,** as JavaScript does: `[!a]` that took `A` would not mean "not a". [90]
- **Case is Unicode's, one character to one character, with English letters kept to themselves in a pattern.** Unicode counts the Kelvin sign as a
  `k`, so a name checked with `[a-z]` and `i` could hold characters that only look English. [94]
- **`[phone]` checks how a number is written, in any country.** Which codes exist changes, and a list of them would be wrong before long. [94]

### Classes and errors

- **`private` is by class, not by object, and children do not get in.** The rule fits in one sentence. It is about names, not secrecy. [50]
- **A constant field can be written by `init` only.** Fixing it at the declaration would rule out the usual case, a constant that depends on an argument. [48]
- **A constant is constant all the way down, under every name.** One rule for lists, maps and objects can be said in a sentence; protecting only the name left ways around it, and only the outermost list left holes in it. [102]
- **A constant has a value of its own.** Making a value read-only where others hold it would change what they can do with it, so it is copied. [102]
- **A `pure` method may read fields and not write them.** One that could not look at `self` would be a function in disguise. [49]
- **In a `with` block a member is found before an outer variable.** The other way round, a new global could silently change an old block. [51]
- **`Error` is an ordinary class, and engine errors are objects of it.** A program catches, extends and raises both in the same way. [52]
- **A budget cannot be caught.** `or_else` does not stop `E6-001` and `E6-002`, so a script cannot swallow its own kill switch. [22]
- **A handler takes the errors of its type and leaves the others as they are.** Handing it a wrong one and then complaining about the type hid the
  error that had happened. [100]
- **An error that is raised again is the same error,** object, place and calls, whether the engine or the program raised it first. What went wrong is where it first went wrong. [101]
- **An error is drawn at the part that is wrong:** the argument, the index or the name, rather than the call or the statement. [61, 84]
- **A hint is something that can be done.** It names the library a function is in or the `self.` a field lacks; where the engine does not know
  what was meant, there is none. Words that other languages have (`null`, `for`, `len`) are in one table, which every error about an unknown word asks. [95, 100]

### Tasks

- **Tasks are cooperative and run on one thread.** Threads would put a lock on every structure and make a program's behaviour depend on timing.
  What a script waits for is the network and the clock, and tasks overlap exactly that. [71]
- **An error in a task is never lost.** It is raised where the task is awaited, and ends the program if nothing awaits it. [71]

## The libraries

- **The name says the library:** `math_sqrt`, `file_read`. A reader sees where a function comes from, and two libraries cannot shadow each other.
  Functions that work on several types (`length`) and conversions (`to_json`) are the exceptions. [31]
- **The engine has no dependencies.** It is C++17 headers and the standard library. That is why hashing and HTTP are its own code, and why there is no
  TLS, which must not be. [25, 77]
- **A library refuses rather than guesses.** JSON is read strictly, a CSV field stays text, a 64-bit number that a `number` cannot hold is an
  error, and a library that cannot represent a result says so. An error at the border is cheaper than a wrong value deep inside. [19, 77, 86]
- **The same answer on every machine.** `DLC:path` knows one separator, `DLC:pack` has no field in the machine's own byte order, and numbers are
  written with `.` in every locale. [77, 86]
- **Files stay inside one folder, the same for modules and `DLC:filesystem`,** checked by one function on the resolved path. [23, 30]
- **More folders are added beside `--root`, not by giving it twice.** With several roots, `"data.txt"` could be a file in any of them, and so could a module. `--allow-read` and `--allow-write` add
  places that only an absolute path reaches, so a relative path means what it meant. `--allow-write` allows reading too: a program that may delete a file and not ask whether it is there would need both options
  every time.
- **A path is followed until nothing is left to follow.** `weakly_canonical` follows the part of a path that exists and works the rest out as text, so `none/../link/file` comes back as `link/file`, with a link in it that nobody looked behind. It is
  asked a second time, and the result has no such link. Random trees and paths compared with Python's `realpath` found this one.
- **On Windows the system says where a path leads, not `std::filesystem`.** GCC's library takes a junction for a plain folder, so a path through one passed for a path inside. An absolute path on a drive or a server that nothing allowed
  is on is refused before it is looked at, because looking at `\\server\share` signs in to it.
- **`list_sort_by` takes the name of a key or a position, since a function cannot be handed over.** A position is for lists in a list, such as what `map_entries` gives. There is no option for descending order: `reverse` says it, and a `true` in a call would not. Equal items keep their order, which is what
  makes sorting by two keys possible without a second form. [99]
- **A number with a fixed count of decimals is text, from `math_to_fixed`,** beside `math_to_base`: a number has no zeros at its end to keep. f-strings have no
  format specifiers for it, which would be a second language inside the first. [99]
- **The network is on by default, and private addresses are not reachable.** See [Running untrusted scripts](../guide/untrusted-scripts.md#network). [25]
- **A response is whole or it is an error.** A body shorter than its `Content-Length`, or in a transfer coding the client does not
  read, is refused; handing over a part as if it were all would hide the fault from the script. [92]
- **A request listens while it speaks.** A server that refuses a large body answers before it has read it, and says why. A client
  that only writes until all is sent reports a broken connection where there was an answer. [93]
- **One `network_request`, not a function for each method.** They would all have taken the same two optional arguments. The headers that
  decide where a request goes and ends are refused, since two answers to that question are how requests are smuggled. A
  redirect to another server takes along only headers known to be harmless, because the client cannot know which of the others are secret. [89]
- **The host gives the hardware.** The engine drives no device, and a part that the host does not give is an error that a script can catch. [78]
- **A library that a build leaves out does not exist in it.** There is no second kind of error for "not in this build". [80]
- **`DLC:pack` has fixed fields only.** A length prefix is two lines with what there is, and a varint has several incompatible forms. [86, 89]

## The engine

- **A register machine, compiled when first needed.** A variable is a register, so `total = total + i` is one instruction. What the compiler
  notices is raised when its line runs; what can be said before the run is the check's to say. See [The bytecode machine](bytecode.md). [67]
- **A call in a script is not a call in C++.** Recursion is bounded by the call depth limit alone, the same on every platform. [68]
- **Errors are C++ exceptions, and nothing else is.** They cost nothing until one is thrown. `return` and `stop` are ordinary control flow. [13, 67]
- **Nothing in the engine forces a frame pointer between a `throw` and its `catch`.** On Windows GCC describes the saved registers of such a
  frame wrongly, and the exception corrupts them. [45, 68]
- **Values are counted, and cycles are found by counting too.** A tracing collector would have to know every place a value can be held, the host's
  included. A reference the engine cannot see counts as one from outside, so the search can fail to free and never frees too much. [74]
- **Nothing recurses as deep as the data.** Values and trees are freed and compared iteratively, and parsers have a nesting limit. [22, 43, 74]
- **No text is longer than the string limit, however it is made,** and text that grows as it is written (JSON, CSV, a display, a
  replacement) is stopped as it reaches the limit, not measured once it is whole. `print` cuts a display short where `to_str` raises,
  since what `print` writes is no value of the program. A message quotes 100 characters of a value, so it does not grow with the data. [90]
- **`x = x + more` adds in place when nothing else holds the value,** a `str` or a list, whatever place `x` is. No other holder can see it, and a loop that
  builds one costs its pieces and not their copies. A variable on the left that is not itself overwritten is such a holder. In `x = x + a + b` the parts are joined first, and checked as they come.
  A list that is added and holds the place itself (`g[1] = g[1] + g`) keeps the old value, so there a new list is made. [80, 82, 90, 98, 99, 103]
- **An error from a library function is offered to the handlers where the function was called,** not in the loop of the machine:
  unwinding a frame as large as the loop's is most of what an error costs. [90]
- **Text from outside is hashed with a key** drawn once per process, so that a file cannot carry keys that all collide. [85]
- **A `str` is shared, immutable to the program, and remembers where it was last read.** Text that is not ASCII gets an index the first time a
  program goes back in it. Walking back byte by byte would need none, but finds other characters in damaged UTF-8 than the walk forward. [24, 89]
- **A list is an array with room at both ends.** Removing an item moves the shorter side, so the first goes for nothing and an index is still one addition. A structure of blocks would slow
  down everything else. [89, 99]
- **`loop each` over a map reads the map, not a copy of its keys,** until a key is about to be added or removed. A list is copied, since its items are open to a host and nothing could tell the loop. [99]
- **A pattern that is only characters is searched for as text.** The matcher itself is as it was, since the number of its steps is a limit that programs can see. [97, 99]
- **Reading a program takes time in proportion to its length.** It happens before the clock of `--timeout` starts, so nothing else
  bounds it. A list of names is looked through while it is short and has a table beside it once it is long. [93]
- **Line ends are not part of a program.** A line break inside a literal is one line feed however the file ends its lines, or the
  same script would give other results after a checkout on Windows. [93]
- **A calculation gives the same digits on every processor.** Compilers join a product and a sum into one instruction that rounds once where there
  is one, so a sum that adds to a product goes through `arith::product`. The functions of the C library, such as `sin` and `pow`, are the system's own. [95]
- **The numbers that programs mostly have are read and written with whole-number arithmetic, the others with the C library.** The arithmetic is exact, so the
  text is the same, and it takes a tenth of the time. `std::to_chars` would do for all of them and brings 233 KB of tables into a static Windows build. [88, 97]
- **The count of a value is an ordinary number inside it.** One engine is used by one thread at a time, so a count that threads can share would only cost: on
  Windows more than everything else that copying a text does. The text of an ASCII character, which all engines used to share, is each engine's own for the same reason. [97]
- **What cannot change is asked once, and what can change is noticed.** A call, a field and a method remember what they found and that the code may do it. Whatever could make that untrue
  (a name declared again, a class that is another engine's) clears it or keeps it from being remembered. [97]
- **The compiler works out what registers hold from finished code, not while it writes it.** One small pass sees every instruction that writes to a register; a rule in each place that
  emits one would have to be kept in step in fifty places. [97]
- **There is no compiler to machine code.** It would be a second implementation of the language for each kind of processor, and iOS, WebAssembly and hardened systems do not let a program make code. [97]
- **A faster `operator new` belongs to the program, not to the engine.** A header that a host includes must not replace the host's allocator behind its back. [97]
- **Plain functions, not one closure type each, are registered** by a library, and code that runs once for a request or an error is
  compiled for size (`CUFF_COLD`). Each lambda that captures something costs a copy of `std::function`'s machinery. [79, 88, 89]
- **One class for hosts, `Engine`, and one kind of value.** A stack of slots as in Lua's API suits C, where a value cannot be held; in C++ it can. [72]
- **Every text given to one engine is part of one program,** so a later text cannot declare a name again. [78]
- **`cuffc` does not destroy its engine.** The process ends right after the run, and freeing a large program's values one by one
  can cost a good part of the run; the system takes the memory back at once. A build with AddressSanitizer destroys it, so the
  teardown stays tested. [92]
- **The engine compiles with MSVC as well as GCC and Clang,** because a Windows host is most often built with it. No name is
  spelt like a macro of `<windows.h>`, and on MSVC a nested run throws its error again only after its `catch` block has ended:
  MSVC runs a `catch` on top of the frames that threw, so rethrowing inside it keeps every deeper run's frames, and an E4-017
  from deep nesting overflowed the stack on its way out. [92]
- **Output that did not get out fails the run.** `cuffc` ends with status 1 when its output could not be written, as Python does;
  a script whose results a full disk swallowed must not look like one that ran. [92]
- **The IDE takes output no faster than it can show it.** What a program prints waits in a queue of a fixed size, so a program that
  never stops printing is held in its own `print`, and the window answers. [92]

## The tools

- **The formatter lives beside the engine and is built from its headers.** It scans with the tokenizer's own functions and checks
  with the parser and the syntax-tree printer, so a change to the grammar reaches it in the same commit, and its version is the
  engine's. [91]
- **What the IDE knows of the functions is generated from the reference,** one table for the colours, completion, the parameter hint and the
  Insert menu. Lists kept by hand had to be corrected with every new function, and a second description of one would drift from the first. [96]
- **The IDE is a layer without a window under a window of parts.** What a text means is worked out by plain functions; the window is one class, put
  together from one file for each part, since the parts share the same editor and terminal. A test keeps two parts from defining one name. [96]
- **A formatted file is proved, not trusted.** The result must parse to the same tokens and the same tree, differ only in
  whitespace and be stable; anything else is refused and left as it was. Rules can be wrong; a refused file costs a report, a
  changed program costs a bug. [91]
- **The formatter keeps every line where it is.** Line numbers are what an error report and `err.line` name, and the engine allows
  a line break only inside brackets, so joining or wrapping lines would change both. [91]
- **The repository is formatted by its own formatter,** and a test fails on a program that is not, so the house style is one set
  of rules and not a habit. [91]
- **One version for everything, set in one place.** The programs are thin over the engine, so a number of their own would say
  nothing the engine's does not. `VERSION.txt` at the root holds it; `engine/Version.h` keeps a copy, so that `engine/` works
  with nothing but its own folder, and `npm/package.json` another, because npm reads nothing else. `sync-version.py` writes
  both and the documentation check compares them. [91]

## How a change is judged

- **Count instructions, not seconds,** for anything the loop of the machine runs: two runs of one binary differ by up to 5% in time. The
  shape of the loop changes with what the compiler inlines into it, so measure after any change to it. [65, 76]
- **Look for work that grows with the square of the size** by timing a function at one size and at eight times that size. [89]
- **Compare with another implementation** (Python's, usually) on many random inputs, and two builds of the engine with each other on random programs. [69, 77] What two builds have wrong
  together only a second interpreter shows, one written from the reference and as plain as it can be. [101]
- **Let the code say where a random text should go next.** Programs made from rules reach what the rules describe. Texts that are changed at random, and kept when they make other code run, reach the rest. [105]
- **A test has to be able to fail.** Run a new tool once with an engine that does nothing, one that refuses everything and one that crashes. [101]
