# Design notes: the archive

The record of the decisions since 1.x, one numbered item at a time, as each was written. A release adds an item and an item is not
kept up to date afterwards, so the older ones name files, functions and spellings that no longer exist. What holds today is in the
[design notes](design-notes.md), which point here by item number for the measurements and the alternatives.

Items 1 to 45 were written for the 3.x language. Where they show code with `set func`, `returnable`, `find ... from`,
`IS`, `&&` or `||`, that is the spelling of the time and the code no longer runs; the engine's behaviour that each item
describes (the order of `async` calls, limits, error locations, and so on) holds unless a later item says otherwise.
Items 46 to 61 record the decisions of 4.0.0 and 4.0.1. Items 62 to 64 record 5.0.0, which are the language as it is now; where
they disagree with items 4, 6, 28, 36, 46 and 53 (the spellings `set`, `change` and `to`, the soft keywords, the type check at
declaration only, the removal of a number as a position, the optional parameter types) they win. Items 67 to 70 record 5.2.0,
in which the engine became a bytecode machine. The items before them that describe how the engine runs a program (`execStatement`,
`evalExpr`, `Environment`, `ExecOutcome`, the stack a call uses: items 13, 21, 22, 24, 29, 30 and 45 among them) describe the
tree-walking evaluator of their time; what a program observes is unchanged unless items 67 to 69 say so. Items 71 to 78 record
6.0.0: item 71 replaces item 1 (the queue of `async` calls became tasks), item 74 replaces the part of item 11 that says a
cycle is never freed, and item 78 replaces the parts of items 59 and 64 that let a shell entry declare a name again. Item 79
records 6.1.0, items 80 and 81 record 6.2.0, item 82 records 6.3.0, item 83 records 6.4.0, item 85 records 6.5.0,
items 86 and 87 record 6.7.0, item 88 records 6.7.1, and item 89 records 6.8.0. A later item has its release in its title.

## 1. The `async` / `await` execution model

*Up to 5.x. Since 6.0.0 a call that is not awaited is a task, which runs when the program waits: see item 71.*

`language.md` (section 6.5) states the model; this item records how the engine implemented it and why.

- When an `async` function is **called with `await`**, it runs to completion right there,
  synchronously, with no event loop or thread, and the value comes back immediately.
- When an `async` function is **called without `await`**, it does not run now. The call goes
  into an internal queue and runs, in the order queued (FIFO), **after all of the top-level
  script's synchronous code has finished**. The return value of a queued call cannot be
  observed (you did not use `await`, so there is no way to receive the value) — `empty` is
  always returned immediately.
    - The queue is drained exactly once, when the whole script finishes. Draining midway (for
      example at the end of each top-level statement) was considered, but then "the async job
      finished before the line right after the one that queued it even ran", which felt no
      different from immediate execution. The rule "it runs after the synchronous code is
      all done" is far easier to understand and actually shows that it runs "later".
      (See `examples/09_async.cuff`.)
    - No real threads or parallelism are used at all — the interpreter's shared state
      (`Environment`, the function table, the regex cache, etc.) is not thread-safe, so
      introducing true concurrency would be a big job that means wrapping all of it in
      mutexes. Putting stability first, only "cooperative deferred execution" was implemented.
- Using `await` on a function that is not `async` raises an `AwaitOnNonAsync` runtime error —
  this way `await` still works as documentation saying "this function is asynchronous".
- `async` and `returnable` are separate modifiers, so they can be used together
  (`set async returnable func ...`), as `language.md` section 6.4 specifies for all modifiers.

## 2. What `.` (the period) means in regex

The escapable-symbol list in `docs/reference/patterns.md` includes `.`, which can make it read as if `.`
had a special meaning ("any one character", as in other regex languages). But CuffScript
already provides an explicit `[any]` token for that role, and "eliminating the complicated
special symbols entirely" is the language's core design philosophy. Therefore:

- **`.` is a literal character by default** (it is treated like any other character). This
  choice keeps behavior from changing unexpectedly when you compare ordinary strings in which
  periods commonly appear — emails, file names, version strings — with `is`.
- `\.` also produces a literal period in exactly the same way (allowed but not required).

## 3. Quotes inside an f-string

An f-string is wrapped in outer double quotes (`"`). If you need a string literal inside a
`{...}` expression (for example to access a key of a map/match result), you **must use single
quotes (`'...'`).** If you use double quotes inside, the tokenizer takes the f-string to end at
that point. This is why the `f"Year: {res['year']}"` example in `docs/reference/patterns.md` section 23
deliberately uses single quotes — this engine actually enforces that convention.

`{{` and `}}` print as a literal `{` and `}` respectively.

## 4. Type checking at declaration time

`set <type> <name> to <value>` checks that the value's runtime type matches the declared type
**only at the moment of declaration**. `change` can later reassign a value of any type (the
type is not re-checked) — this matches the language's overall "dynamic typing style"
philosophy. The one exception: an `empty` value is always allowed regardless of the declared
type. This is so that the `empty` returned when `find`/`match` fails can be stored as is in a
variable of the type you want, and then handled with `or_else` or an `is empty` check.

## 5. When constant names are checked

Both "a constant name that is not all uppercase" and "a `change` on a constant" are checked
**at runtime, when that statement executes** (not at parse time). A constant declaration
inside code that only runs conditionally is not verified until that branch actually executes.

## 6. How the target of a collection `remove` is decided

For `remove <value> from <collection>` on a list: if the value is a **number**, it is treated
as a 1-based index; for any other value, the engine looks for the **value itself** in the list
and removes it (if it is not there, `ElementNotFoundError`, which `or_else` can catch). On a
map it removes by string key, and deleting a key that does not exist quietly does nothing
(the same as the conventional map-delete behavior of other languages).

## 7. `loop match` removed

There was once a third loop form, `loop match <target> is/IS <state> do: ... end`. `LoopStmt::LoopKind` had three values
(`Repeat`, `While`, `Match`), but the interpreter implemented `Match` with exactly the code of `While`, re-checking a
boolean condition on every iteration, and `LoopParser` parsed its condition the same way as `while`'s. It was a complete
duplicate with no functional difference, nobody used it, and it only caused confusion, so it was removed outright
rather than kept as sugar.

`LoopKind` now has only `Repeat` and `While`, `loop match ... do:` is a plain syntax error (`expected 'repeat' or
'while' after 'loop'`), and the debug dump (`ASTPrinter`) was simplified to match. `loop while [condition] do: ... end` covers
the same case.

## 8. Module merging (`use ... from ...`)

- A module file is resolved at the path `running script's directory / <path> / <name>.cuff`.
- A module's top-level functions are registered in the interpreter's global function table and
  become visible automatically.
- A module's top-level variables are copied, after it runs, into the scope that called `use`.
  Since a function is not given a view of global variables on its own (see item 40), a module
  function that reads one of its module's top-level variables must bridge it with
  `change name to global` first; the bridge resolves against the importing script's globals,
  where the module's variables were copied.
- If the same module is loaded more than once (including diamond or circular imports), the
  second and later loads quietly do nothing — this prevents infinite loops while handling the
  common cases safely.

## 9. The `DLC:*` built-in libraries

`language.md` (sections 9 and 10) names the libraries and what they offer. This table is the complete
list of functions this engine registers for each.

| Library           | Functions provided                                                                                                                                                                                                                                                           |
| ----------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `DLC:math`        | `math_sqrt`, `math_abs`, `math_pow`, `math_round`, `math_floor`, `math_ceil`, `math_trunc`, `math_sign`, `math_min`, `math_max`, `math_clamp`, `math_mod`, `math_log`, `math_log2`, `math_log10`, `math_exp`, `math_sin`, `math_cos`, `math_tan`, `math_asin`, `math_acos`, `math_atan`, `math_atan2`, `math_pi`, `math_e` |
| `DLC:string`      | `str_upper`, `str_lower`, `str_trim`, `str_trim_start`, `str_trim_end`, `length`, `contains`, `index_of`, `str_starts_with`, `str_ends_with`, `str_repeat`, `str_pad_left`, `str_pad_right`, `str_char_code`, `str_from_char_code`                                          |
| `DLC:time`        | `time_now`, `time_timestamp`                                                                                                                                                                                                                                                   |
| `DLC:random`      | `random_float`, `random_int`, `random_seed`, `random_choice`, `random_shuffle`                                                                                                                                                                                                 |
| `DLC:list`        | `list_sort`, `list_reverse`, `list_join`, `list_unique`, `list_sum`, `list_average`, `list_flatten`, `list_range`, `length`, `contains`, `index_of` — all return a new value without changing the original                                                                    |
| `DLC:map`         | `map_keys`, `map_values`, `map_has_key`, `map_entries`, `map_merge`, `length`, `contains` — see items 22–24                                                                                                                                                                    |
| `DLC:convert`     | `to_number`, `to_str`, `to_boolean` — explicit type conversion (also core built-ins, so they are always usable without `use`)                                                                                                                                                  |
| `DLC:json`        | `to_json`, `from_json` — see item 19 below                                                                                                                                                                                                                                      |
| `DLC:network`     | `network_get`, `network_post`, `network_request` — a real HTTP/1.1 client. See the "DLC:network" entry in `SECURITY.md`                                                                                                                                                                            |
| `DLC:filesystem`  | `file_exist`, `file_size`, `file_read`, `file_readlines`, `file_write`, `file_add`, `file_remove` — see item 30 below and the "DLC:filesystem" entry in `SECURITY.md`                                                                                                           |

Only `length`/`contains`/`index_of` are exceptions with no prefix — they are deliberately
designed to share the same polymorphic implementation (`nativeLength`/`nativeContains`/
`nativeIndexOf`) across the str/list/map types, and splitting them into `str_length`/
`list_length`/`map_length` would instead lose the advantage of these functions that "accept
any value". `to_json`/`from_json`/`to_number`/`to_str`/`to_boolean` were also left as they are,
because their names already show their direction/domain. All other function names were
unified to the `library_verb` form (for example `math_sqrt`, `str_upper`, `list_sort`) —
in earlier versions they had no prefix at all, like `sqrt`, `upper`, `sort`, so you could not
tell which library a function belonged to from the name alone, and there was also a risk of
(unintended) collisions when several libraries registered the same name. **This is a
backward-incompatible change** — existing scripts have to rename every function to the new
names.

What was found while adding `DLC:list`/`DLC:convert`: when a library name overlapped with a
language reserved word such as `list`, `count` or `find`, there was a bug where `use DLC:list`
did not even parse (because `ImportParser` accepted only `IDENTIFIER` tokens as names). It is
now fixed so that any "token made of letters", whether IDENTIFIER or reserved word, is
accepted as a name — so the problem will not recur no matter which DLC/module names are added
in the future. It later turned out that the same problem existed across variable/function/
parameter/loop-variable name declarations in general (`add`, `count`, `find`, `split`,
`replace`, `match`, `in`, `by`, `not` and `global` could not be used in that position), which
item 28 covers as a whole.

## 10. Safety nets for regex matching

The "maximum match step count (Step Limit) and time limit (Timeout)" that `docs/reference/patterns.md`
requires are implemented directly (`engine/regex/RegexMatcher.h`): the defaults are 200,000
steps, 500 ms, and a recursion depth of 3,000. If any of the three is exceeded, matching
stops and a recoverable `RegexRuntimeError` is thrown (the script does not hang, and can
handle it with `or_else`).

## 11. Lists and maps are reference types

Lists and maps are implemented with `shared_ptr`, so when assigned to a variable or passed as
a function argument the value is not copied and the same storage is shared (the same as
Python/JS). Numbers, strings, booleans and `empty` are copied by value.

*Since 6.0.0 cycles are freed (item 74); the rest of this item holds.*

Because they are reference-counted, a list or map that contains itself (`add a to a`) is never
freed: the reference cycle keeps it alive until the process exits. Printing and comparing such
structures is safe (see `tests/cases/values/value_semantics.cuff`), and a one-shot `cuffc` run is
unaffected, but a long-lived host that runs many scripts in one process should be aware that a
script which builds cycles leaks that memory.

## 12. Functions are not values

Since the spec explicitly says that closures and nested functions are not supported, a function
is not a kind of `Value`; it is managed in a separate name table inside the interpreter
(`userFunctions_`). A function declaration that is not at the top level (nested inside another
function) throws a `NestedFunctionNotSupported` error.

(Release 3.0.0 once lifted this restriction and introduced closures treated as values, but the capture was implemented as "by value, once at definition time" — the
only approach that could be implemented safely without the far bigger change of turning the
stack-based `Environment` into a heap-based one — and as a result a closure that captured a
scalar such as a number or string did not accumulate state between calls. The counter
pattern, the "classic example" of closures, did not work; a half-finished feature like that
did not fit the direction of this language (for beginners, easy and light), so release 3.1.0 removed the feature
and this item was restored.)

## 13. `return`/`stop` are not C++ exceptions (performance + correctness)

In v0.1.x, `return`/`stop` were implemented as C++ exceptions (`ReturnSignal`/`StopSignal`)
and caught with `catch` at function-call/loop boundaries. That had **two problems**.

- **Performance**: throwing and catching a C++ exception costs microseconds. Because that cost
  was paid every time a function `return`ed, recursion-heavy scripts spent most of their run
  time on it. Measured: for `fib(27)` (about 630,000 calls) it **improved from 2.75 s to
  0.26 s** (about 10.7×).
- **Correctness**: the `catch` that caught `stop` existed only around loop bodies, so using
  `stop` inside a function (without a loop of its own in that function) passed straight through
  the function-call boundary and had a bug that **cut off the loop of whoever called that
  function**. On top of that, using `stop` or `return` at the top level with no loop/function
  let an exception that nobody could catch escape out of `main()`, and **the process died**
  (`std::terminate`, SIGABRT).

Now `execStatement`/`execBlock`/`execIf`/`execLoop` all return an ordinary value called
`ExecOutcome` (`Normal`/`Return`/`Stop` + value + location) and pass it upward
(`engine/interpreter/Signals.h`). `catch` is used only for real `CuffError`s (actual errors).
As a result:

- `stop` is explicitly consumed by `execLoop` and never leaks out to whoever called the
  function. Using `stop` without a loop inside a function is now a clean `StopOutsideLoop`
  runtime error (not a crash).
- Using `return`/`stop` at the top level is handled cleanly as a `ReturnOutsideFunction`/
  `StopOutsideLoop` error (again, not a crash).

When you add new control flow (for example `continue`, `break with label`), add a new case to
`ExecOutcome` and handle that signal explicitly at the point that should "consume" it (a loop?
a function?) — do not bring exceptions back, or the performance problem eliminated this time
comes right back.

## 14. String indexing/slicing is by UTF-8 code point

`str[i]`, `str[i~j]` and `length()` (DLC:string) work by **UTF-8 code point**, not by byte
(`engine/common/Utf8.h`). A precomposed Hangul syllable is a single code point, so
`"안녕하세요"[1]` correctly returns "안" — previously it was byte-based, so indexing/slicing a
Hangul string cut through the middle of a multi-byte sequence and produced broken bytes.

Grapheme clusters (jamo composition, emoji ZWJ sequences, etc.) are not handled — code points
suffice because, as long as Hangul is typed as precomposed (NFC) rather than composed jamo,
each character is already a single code point. `contains`/`starts_with`/`ends_with`/`+`
(concatenation) were left byte-based as they always were — UTF-8 is a self-synchronizing
encoding, so byte-wise search/concatenation never crosses a code point boundary and already
works safely.

The regex engine also works per code point — see item 17 below.

## 15. Type conversion (`to_number`/`to_str`/`to_boolean`) is built in by default

They can be used right away without `use DLC:convert` (`registerBuiltins` calls
`registerConvertDLC` internally). They still work if you write `use DLC:convert` — it only
registers the same functions once more, which is harmless. The other DLC functions
(`math`/`string`/`list`/`random`/`time`) still need `use` — converting a string received from
`input()` into a number is a very common pattern, so it was moved into the defaults, but making
everything else built in as well would leave `use` itself meaningless, so that was not done.

## 16. Regression tests (`tests/`)

`bash tests/run.sh` runs all of `tests/cases/` (success cases, output diff), `tests/errors/`
(failure cases, error code check), `examples/` and `examples/error_cases/`. When you add a
feature or fix a bug, add the related case to `tests/` as well (see `tests/README.md`). It runs
automatically on every push/PR from `.github/workflows/build-and-test.yaml`.

Two real bugs were found and fixed while building these tests:

**The regex recursion depth limit was too high, causing a real stack overflow (SIGSEGV).**
Matching a pattern that recurses deeply and linearly, such as `[any]+`, against a 25,000
character string killed the process — `depthLimit` had been set to 20,000, but on measurement
the real crash with an 8 MB stack already happened near ~19,500, so the real stack blew before
the safety net I had built (throwing an exception) could even trigger. `depthLimit` was
lowered to 3000 (more than 6× headroom against the observed crash point), and it was
confirmed that everything from 100 characters up to 1,000,000 characters either terminates
normally without a crash or cleanly throws `RegexRecursionLimitExceeded` (E3-103). Lesson: even
a number you thought was "conservative enough" cannot be trusted without measuring.

**The range of cases where a reserved word cannot be used as an identifier was wider than
expected (recorded here when found; fixed later — see item 28).** `set number add to 5` and
`set returnable func add(...) do:` both produced parse errors — common words used as syntax
keywords, such as `add`/`count`/`find`/`split`/`replace`/`match`/`in`/`by`/`not`/`global`,
could not be used as variable or function names at all. It has the same cause as the DLC-name
problem in `ImportParser` (a strict check of only `TokenType::IDENTIFIER`), but this time it was
spread across every point that declares a name, such as `DeclarationParser`/`FunctionParser`, so
the scope was larger. `tests/errors/functions/argument_count_mismatch.cuff` had originally tried to use
the function name `add`, ran into this problem, and worked around it with `combine`.

## 17. Regex matching is codepoint-based (not byte-based)

_(Notes from here on are written in English.)_

The matcher walks the subject string one **UTF-8 codepoint** at a time, not one byte.
Positions are still stored as byte offsets internally — that keeps `substr()` on captures
free and avoids building an index table per match — but every place that _advances_ a
position now consumes a whole codepoint (`engine/common/Utf8.h`).

What this changes, concretely:

- `[any]` matches one codepoint. `"안녕하세요" is "[any]5"` is now true (it was false
  before, because the string is 15 bytes).
- A literal non-ASCII character written directly in a pattern (`"안녕"`) is compiled into a
  single multi-byte literal node and compared as one unit, instead of byte-by-byte.
- Negated sets (`[!num]`, `[!a-z]`) match a non-ASCII codepoint. This is the one case where
  a named class _can_ apply to multi-byte text, and it's handled by testing the whole
  codepoint rather than each byte.
- `search()` only ever starts an attempt at a codepoint boundary, and `[one:...]`
  alternatives must also _end_ on one — otherwise a match could span a partial character
  and `substr()` would produce mojibake.
- `[edge]` treats any non-ASCII codepoint as a word character, so `[edge]안녕[edge]` works.
  This follows the spec's own definition (patterns.md section 17: the boundary between a word
  and whitespace/punctuation/string-start/end).

What deliberately stays ASCII-only, per the spec's explicit wording:

- `[let]` (English alphabet), `[low]`, `[up]`, `[str]` (English letters + digits),
  `[word]` (English letters + digits + underscore — an _identifier_ class), `[num]`, `[hex]`, and the
  `[int]`/`[float]`/`[email]`/`[phone]`/`[url]` presets. `"안녕" is "[let]+"` is false.
- `[any]` is the token for "any character in any language" — patterns.md describes it as
  "every letter and symbol in the world except a line feed".

So `[word]` excluding Korean while `[edge]` includes it is not an inconsistency: `[word]` is
documented as an identifier class, `[edge]` as text segmentation. They serve different jobs.

Case-insensitive matching (`IS`, flag `i`) remains ASCII-only folding — correct Unicode case
folding needs a real Unicode table, and it is a no-op for scripts without case (Hangul, CJK,
Thai, ...), which is the common case here. Grapheme clusters (combining jamo, emoji ZWJ
sequences) are likewise out of scope, same reasoning as section 14.

## 18. Indices and range bounds must be whole numbers

`list[i]`, `str[i]`, `x[i~j]`, and `loop repeat i to A ~ B` all reject a fractional value
with `FractionalIndex` (E4-024) instead of silently rounding it, which is what the engine
used to do. A computed index that lands on `2.5` almost always means the _calculation_ is
wrong; rounding it hides the bug and produces a plausible-looking wrong answer.

Whole-valued doubles still work, since CuffScript has a single `number` type and `6 / 2`
legitimately produces `3.0` — only genuinely fractional values are rejected. Round
explicitly (`round`/`floor`/`ceil` from `DLC:math`) when that's what you mean.

## 19. `DLC:json`

JSON maps onto the value model almost exactly, so the mapping is the obvious one:
object ↔ `map`, array ↔ `list`, string ↔ `str`, number ↔ `number`, `true`/`false` ↔
`boolean`, `null` ↔ `empty`. `to_json(value)` produces compact output;
`to_json(value, indent)` pretty-prints with `indent` spaces (0-10).

Parsing is deliberately **strict** (RFC 8259): trailing commas, single-quoted strings,
unquoted keys, leading zeros, `NaN`/`Infinity`, and trailing content after the value are all
rejected. Being lenient here is how malformed data gets into a system unnoticed — a parse
error at the boundary is much cheaper than a wrong value deep inside a program. `\uXXXX`
escapes are decoded, including surrogate pairs, so `"\ud83d\ude00"` round-trips to a real
emoji rather than two broken halves. Output leaves UTF-8 bytes unescaped, keeping Korean and
emoji readable instead of `\uXXXX` soup.

Serializing a `match` result, `NaN`, or `Infinity` fails rather than inventing a
representation JSON doesn't have. Nesting is capped at 200 levels so a hostile input can't
overflow the stack during parsing.

## 20. Error-code hygiene

Two conventions, both checked during a full audit of every throw site:

- **Message capitalization is uniform**: every error message starts lowercase, because it's
  always rendered after a `...at line N, column M: ` prefix. (Parser messages used to start
  uppercase while runtime messages started lowercase.)
- **`ArgumentError` means the wrong _number_ of arguments; `ValueError`
  (`InvalidArgumentValue`, E4-025) means the right number but a value the function can't
  use** — `sqrt(-1)`, `to_number("abc")`, malformed `from_json` input, `random_int(5, 1)`.
  These previously all reported as E4-010 `ArgumentCountMismatch`, which was simply the wrong
  code for them.

When adding a builtin, pick the code by what actually went wrong, and keep the message
lowercase. Add a hint only when there's a concrete next action for the reader — a hint that
just restates the message is noise.

**Tag format.** Codes are printed as `E<category>-<number>` with a 3-digit zero-padded number
(`errorCodeTag()`, `ErrorCodes.h`): `4005` → `E4-005`, `2001` → `E2-001`. The enum values
themselves (`ErrorCode::DivisionByZero = 4006`, ...) are unchanged — only the printed tag is
split into category and number, so the 4005-style value in C++ and the `E4-005` seen by users
are the same code. The dash is what keeps the tag unambiguous when a category number needs
more than one digit (a 10th category would print as `E10-001`, where the old style would have
printed `E10001`). Capacity within a category is still 999 numbers. Every `.expected_code`
file, `note: E####` header comment, and doc example was converted; `tests/run.sh`/`run.ps1`
match the bracketed tag as a plain substring, so they needed no change.

## 21. Interpreter performance work

Two structural changes, both driven by `gprof` profiles of a recursion-heavy benchmark
rather than guesswork. The lesson from both: the bottleneck was not where it seemed.

**Operators are enums, not strings.** `BinaryOp`/`UnaryOp` used to store the operator as a
`std::string` (`"+"`, `"is"`, ...) and `evalBinaryOp` dispatched with an
`if (op == "is") ... else if (op == "+")` chain. The profile showed **16.2 million string
comparisons** for a 635k-call benchmark — roughly 25 per call, by far the single largest
cost in the engine. The chain is now a `switch` over `BinOp`/`UnOp` enums assigned at parse
time. Measured on `fib(27)`: 0.241s → 0.149s (38% faster).

**Variable and function names are interned to integer IDs** (`engine/common/NameInterner.h`).
The parser assigns each identifier a dense `uint32_t`; `Environment` stores and compares
those instead of strings, so a scope lookup is an int compare over a contiguous vector. A
benchmark with 400 globals went from 0.059s to 0.027s. Names are still kept alongside the
IDs for error messages, and a string-taking `declare` overload remains for the cold module-
merge path.

Where it stands now, versus before any of this session's work:

| benchmark                       | before |  after |
| :------------------------------ | -----: | -----: |
| `fib(27)` (635k calls)          | 0.241s | 0.140s |
| 2M-iteration loop with `change` | 0.287s | 0.173s |
| 400 globals, 200k lookups       | 0.059s | 0.027s |
| 3-argument call overhead        |  252ns | ~145ns |

**What would come next, and why it hasn't been done.** The profile is now dominated by
`evalExpr` itself — AST node dispatch and `Value` copies — which is the intrinsic cost of a
tree-walking interpreter. Getting substantially past this means compiling to bytecode and
running a stack VM, which is a rewrite of the execution core rather than a refactor of it.
That is a reasonable next step if a real workload demands it; it is not worth the risk on
speculation, and the current engine is in the same performance range as CPython on
call-heavy code.

## 22. Recursion safety and resource limits

Every native-stack recursion in the engine is bounded, so no script can crash the
process; hostile or accidental input ends in an ordinary error code instead. All numeric
limits live in one file, `engine/common/Limits.h`, and the values are on the generated page
[limits](../reference/limits.md); this item records the design, not the numbers.

**Parser.** `ParseDepthScope` (in `ParserCore.h`) counts native recursion across all parsers,
including the nested parser used for f-string expressions, and fails with `E2-008` beyond
the nesting limit (parentheses, lists, maps, unary chains or blocks). Chains that the parser
builds iteratively (`1+1+1+...`, `a[1][1]...`) are bounded by `Expr::height`, computed when
each node is constructed (`E2-008` beyond the expression limit). Source larger than the size
limit is rejected (`E2-009`).

**Evaluator.** A depth counter alone cannot bound stack use: a function body with many
nested blocks uses far more stack per call than a flat one. So `evalExpr` and `execStatement`
compare the real stack pointer with a budget derived from the actual stack size (on Linux,
`pthread_getattr_np`; elsewhere a fixed default, `Interpreter::Config::stackBudgetBytes` to
override). Exceeding it raises the catchable `E4-017`, the same code as the call-depth limit.
Regex matching checks a hard floor below that budget, so it fails with `E3-103` rather than
overflowing when the interpreter is already deep. Items 43 and the [resource
limits](resource-limits.md) page describe what changed later: long chains are evaluated and
freed iteratively, and a configured budget is clamped to the stack that exists.

**Values.** Nested lists/maps are destroyed iteratively (`dismantleValues`), and `is` compares
iteratively, so depth never matters; circular structures of the same shape compare equal.
Printing marks cycles (`[...]`, `{...}`) and stops at a nesting depth. `to_json`/`from_json`
stop at their own, lower depth.

**Sizes.** Strings and lists/maps are capped (`E4-026`), enforced where they can grow: `+`,
f-strings, `join`, `repeat_str`, padding, `range`, `flatten`, `merge`, regex
`replace`/`find`/`split` results and the async task queue. Running out of memory anyway is
reported as `E6-003` instead of terminating the process.

**Execution budget (opt-in).** `--max-steps N` and `--timeout MS` (or `CuffEngine::Options`)
bound loop iterations plus function calls, and wall-clock time. Both are off by default. They
raise `E6-001`/`E6-002`, which live in the 6000 range and are deliberately **not** catchable by
`or_else`, so a script cannot swallow its own kill switch.

**Regex.** Group nesting, quantifier counts and pattern size are capped. Each
find/replace/split/count also has an overall time allowance (5 s plus 2 s per MiB of input) on
top of the existing per-attempt limits, and the compile cache is bounded.

Tuning: the numbers were chosen so that ordinary programs never notice them (10M-element
lists, 2M regex matches and deep recursion with rich bodies all still work). Raise them in
`Limits.h` if a workload needs more, and run `python3 tools/docs.py generate`.

## 23. Module sandbox

`use name from path` may only load files inside a root directory: the running script's
directory by default, or `--root <dir>` / `CuffEngine::Options::rootDir`. Absolute paths and
paths that resolve outside the root (`..`, or a symlink pointing out, checked on the
canonicalized path) fail with `E5-006`. A module must be a regular file no larger than the source
limit, and imports may nest 64 levels (`E5-007`). Errors show the path as written in the script
rather than the host's absolute path. A failed import no longer marks the module as loaded,
and its AST is kept alive even if its body fails, so functions it registered can never dangle.

## 24. Built-in functions and performance

**Added.** `type_of` (always available); `DLC:math` `mod` (floored), `clamp`, `sign`, `trunc`,
`log`, `log2`, `log10`, `exp`, trig functions, `pi`, `e`, `round(x, digits)`; `DLC:string`
`trim_start`, `trim_end`, `index_of`, `repeat_str`, `pad_left`, `pad_right`, `char_code`,
`from_char_code`; `DLC:list` `sum`, `average`, `flatten`, `range`; `DLC:random` `random_seed`,
`choice`, `shuffle`; and a new `DLC:map` with `keys`, `values`, `has_key`, `entries`, `merge`.
`length`, `contains` and `index_of` work on strings, lists and maps and are available from
whichever of `DLC:string`/`DLC:list`/`DLC:map` is imported. `min`/`max` also accept a list.

**Hardened.** `sort`, `min`, `max` and `clamp` reject NaN instead of misordering (sorting NaN
was undefined behavior). `pow`, `log`, `asin`, `acos`, `mod` reject domain errors and results that
are not finite. `to_number` accepts only plain decimal text (no `nan`, `inf`, hex floats or
trailing garbage). Whole-number arguments are range-checked to +/-2^53 (`random_int` used a
32-bit `long` under WebAssembly). `unique` is O(n) for numbers and strings. `upper`/`lower`
map Latin, Greek and Cyrillic letters, not just ASCII. Number formatting no longer builds an
`ostringstream` per value.

**Performance.** Strings are immutable and shared (`StrData`): reading a variable or passing a
string never copies its text, literals are built once at parse time, and ASCII-ness, codepoint
count and a codepoint cursor are cached, so indexing and `length` are O(1) for ASCII text and
amortized O(1) for sequential access on other text (a 1 MB string read 20,000 times went from
19.7 s to 6 ms; a 20,000-character index loop from 0.55 s to 12 ms). Environments keep their
name index up to date incrementally (20,000 globals: 3.8 s to 0.05 s). Native and user
functions are looked up by interned id; cold error paths are out of line, which shrinks the
hot recursion frames and the stack used per call by about a quarter. Tokens are moved rather
than copied between pipeline stages.

## 25. v2.0.0: nesting ceiling, tuples, `pure`, `func`, and DLC:network

**Nesting depth raised to 512.** `limits::kMaxParseDepth` (256 -> 512) governs source-level
nesting: parentheses, list/map literals, and `if`/`loop`/`or_else` blocks. Raising the counter
alone would have been unsafe on a small native stack (the parser recurses on the real C++
stack with no bytecode to unwind into) — measured empirically, 512 levels of nested
parentheses can need over 1 MiB of native stack, more than Windows' 1 MiB default thread
stack. The parser now also primes a stack-pointer floor at the start of every `Parser::parse()`
call (`ParseStackFloorScope`/`parseStackFloor()` in `ParserCore.h`), sized from the real
available stack (`availableStackBytes()`, extended below) and checked by every
`ParseDepthScope`, mirroring the interpreter's own stack guard. Other depth-like limits
(`kMaxRegexNesting`, `kMaxImportDepth`, `kMaxValueDepth`) were left as they were — this change
is scoped to source nesting only, not the size/collection/regex limits from v1.6.0.

**`availableStackBytes()` is now cross-platform** (`engine/common/Attributes.h`): Linux via
`pthread_getattr_np`, macOS via `pthread_get_stackaddr_np`/`pthread_get_stacksize_np`, Windows
via `GetCurrentThreadStackLimits`, and Emscripten via `emscripten_stack_get_free()`. Previously
Linux-only; both the parser's and the interpreter's stack guards now adapt to the real stack
everywhere instead of guessing on three of the four shipped targets.

**`constant list` (tuple).** `constant` now works on `list` as well as scalars, giving a
Python-tuple-style read-only list — no new value type: `ValueList` gained one field,
`isConstant`, checked at every mutation site (`add`/`remove`, and the final container in
`resolveContainerSlot`, which is also what `change x[i] to v` and CollectionOp's `Replace` go
through). Declaring one (`execDeclaration`'s `freezeList`) always copies the initializer into a
fresh `ValueList` before freezing it, specifically so `set constant list T to existing_var`
can't reach back and silently freeze `existing_var`'s own list — `List` is a reference type
(`engine/interpreter/Value.h`), so without a defensive copy the two names would share one
backing object. The immutability travels with that object, not with any one variable name: an
alias or a function argument bound to the same frozen list is blocked too (`execChange`'s
existing name-based constant check was narrowed to whole-variable reassignment only; an
indexed write now falls through to the value-level check, which is what makes both the alias
case and shallow nesting — mutating a plain list found _inside_ a frozen tuple is allowed, only
the tuple's own slots are frozen — work correctly). `constant map` was not added; the ALL-CAPS
naming rule is unchanged and applies to constants of every type as before.

**`function` renamed to `func`.** A straight keyword replacement (`lexer/KeywordClassifier.h`),
not an alias — existing scripts using `function` need a one-word find-and-replace. Every
example, test fixture, and doc code sample was updated.

**`pure` functions.** A new independent modifier (`async`/`returnable`/`pure` combine in any
order): `set pure func f() do: ... end`. Enforcement lives entirely in `Interpreter`, not
`Environment` — `FrameGuard` now also carries `isPure`, and the three places that resolve a
name against an `Environment` (`evalExpr`'s identifier case, `execChange`, `execCollectionOp`)
each check `currentFunctionPure_ && look.owner == &globalEnv_` and raise the new
`PureFunctionGlobalAccess` (E4-027) before the read/write happens; `change x to global` is
rejected at the bridge itself, before it can even register. The restriction is on that
function's own body, not the whole call graph: a pure function calling a non-pure one is fine,
and the callee's own purity (or lack of it) governs its own body, exactly as `returnable` and
`async` already worked per-call via the same `FrameGuard`. Removing `pure` is a complete,
literal escape hatch, by construction — there's no separate override flag to keep in sync.
_(Update, item 26: the restriction to a function's own body was tightened; a pure function may now call
only other pure user-defined functions (library functions are exempt). Update, item 40: the three per-site checks described above were replaced by the single
failure path `throwUnresolved()`, which raises the same `PureFunctionGlobalAccess` error.)_

**`DLC:network`.** A dependency-free HTTP/1.1 client, `engine/net/HttpClient.h`: POSIX sockets
on Linux/macOS, Winsock2 on Windows (the one file in the engine with `#ifdef _WIN32` socket
code). Plain HTTP only — no TLS, so `https://` fails with a clear error rather than silently
talking plaintext to an HTTPS port. `get(url)` and `post(url, body[, content_type])` return
`{"status", "ok", "body"}`; connection/DNS/timeout failures raise `NetworkRequestFailed` (E4-028),
catchable via `or_else` like any other runtime error. Handles chunked transfer-encoding,
`Content-Length` framing, and 301/302/303/307/308 redirects (303, and 301/302 for an original
POST, downgrade to GET per common client behavior; 307/308 preserve method and body), each
capped (`limits::kHttpMaxRedirects`). Every resolved address is checked against loopback/
private/link-local ranges (`net::isPrivateOrLoopback`, IPv4 and IPv6, checked on the concrete
`sockaddr` right before connecting, not the hostname text) and rejected unless
`CuffEngine::Options::allowPrivateNetworkTargets` opts in — the same "safe by default, widen
explicitly" shape as the module sandbox's `rootDir`. `networkEnabled` (default true) lets an
embedder turn `DLC:network` off entirely for untrusted scripts. Both are also CLI flags
(`--allow-private-network`, `--no-network`). See `SECURITY.md` for the reasoning.

**Windows build fix.** Cross-compiling with `x86_64-w64-mingw32-g++` surfaced a real bug:
`<windows.h>` (pulled in by `Attributes.h` for `GetCurrentThreadStackLimits`) `#define`s `TRUE`,
`FALSE` and `IN` as bare macros, silently mangling `TokenType::TRUE`/`FALSE`/`IN` wherever
`Attributes.h` was included first (`TokenType::TRUE` would macro-expand to `TokenType::1`,
failing to compile). Fixed with `WIN32_LEAN_AND_MEAN`/`NOMINMAX` plus targeted `#undef`s right
after the `windows.h` include. The Windows build was not previously exercised with a real
toolchain; it now compiles cleanly under mingw-w64 (`x86_64-w64-mingw32-g++`, `-lws2_32`).
Actually running the cross-compiled binary could not be verified in this environment (no
working Windows/Wine runtime available) — only compilation was confirmed.

**Performance.** Two changes, both measured, both kept because neither regresses anything:
`std::get<T>` calls in the `evalExpr`/`execStatement` dispatch were replaced with
`std::get_if<T>` (avoids the exception-handling path `std::get` carries even though the kind
check already guarantees the right alternative), and `evalCall`/`invokeAwaited`/
`callUserFunction` now recycle their argument vector and the callee `Environment`'s variable
storage across calls (`Interpreter::argsPool_`/`envVarsPool_`, capped, RAII-returned on every
exit path including exceptions) instead of allocating fresh each call. Two other ideas were
tried and measured to have no real benefit on this toolchain (glibc 2.39), so were **not**
adopted as load-bearing optimizations: replacing `shared_ptr`'s atomic refcounting with a
non-atomic one (glibc's `__libc_single_threaded` fast path already makes single-threaded
`shared_ptr` copies non-atomic in practice) and a broader allocation-pooling scheme beyond the
call path above (glibc's per-thread tcache already caches same-size small allocations about as
well as a hand-rolled pool would). Net effect: recursive/call-heavy code (`fib(30)`) is
modestly faster (~7%); pure arithmetic loops, which make no allocations to begin with, are
unchanged — a tree-walking evaluator's per-node cost was already close to its practical floor
after v1.6.0's work, and closing that gap further would mean the bytecode VM this project is
deliberately deferring, not a tuning pass.

---

## 26. Pure-function hardening: call-graph propagation

`pure` originally only checked a function's own body (see item 25). That left a trivial
escape hatch: `set pure func f() do: g() end` where `g` touches globals — `f` never
touches a global *directly*, so the old check passed, but calling `f` still reached a
global through `g`. `checkPureCallAllowed()` (`Interpreter.h`) now runs at every call
site (`evalCall`, `invokeAwaited`) and rejects a pure caller invoking a non-pure
*user-defined* function, with a new error, `PureFunctionImpureCall` (E4-029).
Native/DLC functions are still exempt — they never touch a CuffScript `Environment` at
all, so they can't reach a global through this route regardless. Recursion and
pure-calling-pure remain unrestricted, since `decl.isPure` is checked per callee, not
per call depth. This is a **behavior change**: `tests/cases/functions/pure_functions.cuff`'s old
"pure calling non-pure is fine" example no longer holds and was rewritten; the same
scenario now lives in `tests/errors/functions/pure_func_call_impure.cuff` as an E4-029 case.


## 27. Global-bridge bug: `Environment::resolve()` checked the bridge before the local

`change x to global` (item 25, and the earlier feature it hardens) had a real, reproducible
bug: `resolve()` checked whether a name was in the current function scope's
`globalDeclared_` list *before* checking for an actual local (`findLocal`) at each level.
Once a name was bridged, any later *local* redeclaration of the same name in that same
call — most visibly a `loop repeat x to 1 ~ 3` reusing a bridged `x` as its loop
variable — became permanently invisible to reads for the rest of that call: every read
saw the stale global instead of the loop's own counter, silently, with no error. The fix
is a one-line reordering: check `findLocal` first at every level (including the function
scope itself), and only fall back to `globalDeclared_`/true-global when no local exists
— restoring the same "innermost declaration always wins" rule the rest of the language
already follows. This also incidentally fixes the same class of misattribution in the
`pure` global-access check (`currentFunctionPure_ && look.owner == &globalEnv_`), which
could previously misreport an ordinary shadowed local as forbidden global access.
Regression test: `tests/cases/functions/global_bridge_shadowing.cuff` (loop-variable shadowing and
the `or_else` declaration-recovery placeholder, which hits the identical bug from a
different angle).

_(Update, item 40: the "fall back to the true global when no local exists" step described above
was itself the cause of a second bug — a function could read and write globals without any
bridge — and was removed. A function now resolves only locals plus the names it bridged.)_

## 28. Reserved words as identifiers

`add`, `count`, `find`, `split`, `replace`, `match`, `in`, `by`, `not`, and `global`
could not be used as a variable, function, parameter, or `loop repeat` variable name —
every name-declaring/-referencing spot checked `TokenType::IDENTIFIER` specifically,
which a reserved word never is, even though the exact same problem for DLC/module names
was already fixed by relaxing that check to `isWordLikeToken()` (item 9). The fix does the
same thing everywhere else names are declared: `DeclarationParser` (`set` variable name,
`change` target), `FunctionParser` (function name, parameter names), `CollectionOpParser`
(the collection name in `add`/`replace`/`remove`), `LoopParser` (the `repeat` loop
variable), and `RegexExprParser::looksLikeCollectionReplace` (the 2-token lookahead that
tells the statement and expression forms of `replace` apart) all now accept any
word-shaped token via the shared `isWordLikeToken()` (moved from `ImportParser.h` to the
more central `ParserCore.h`).

Reading one of these names back in an *expression* needed separate handling in
`LiteralParser::parsePrimary` (`ExpressionParser.h`), since that's the one place a
keyword's token type is dispatched on to decide what to parse:
- `add`, `to`, `in`, `by`, `global`, `not`, `from` have no meaning anywhere in expression
  grammar — every existing use of each is consumed via an explicit `p.consume(...)` at a
  fixed grammar point, never checked as "does an expression start here". They're always
  safe as a bare identifier reference (`isBareIdentifierKeyword()`).
- `match`/`find`/`replace`/`split`/`count` are different: each already has its own
  primary-position construct (`match X from Y`, `count "p" in y`, ...). Disambiguating
  "the construct" from "a bare name of the same word" uses one token of lookahead
  (`canStartExpressionToken()`/`looksLikeConstructContinuation()`): if what follows can't
  plausibly start that construct's required sub-expression, it's a name instead. `(` and
  `[` are deliberately excluded from that lookahead even though they can start an
  expression, because `split(...)`/`count[0]` need to mean "call/index the
  variable/function named split/count" (handled by ordinary postfix parsing after
  `parsePrimary` returns a plain identifier) — including them would make it impossible to
  ever call or index something with one of these five names again.

This is necessarily a judgment call about which collisions are safe to resolve
mechanically, not a complete lifting of every keyword restriction — see the note on
`language.md` section 1.5 (Names and reserved words) for exactly which words are covered. `not`'s only other grammar role is the
`is not` comparison (`parseComparison`'s own `p.check(TokenType::NOT)`, unrelated to
`parsePrimary`), so there's no interaction between using `not` as a variable and using it
in an `is not` comparison. Regression test: `tests/cases/values/reserved_words_as_identifiers.cuff`.

## 29. Caret (`^`) marker in error messages

Errors now show the offending source line with a `^` under the exact column, e.g.:

```
[E2-001] Syntax Error at line 4, column 10: unexpected token ')' in expression
    print(x +)
             ^
```

`CuffError`/`SourceLocation` themselves are unchanged — a raw `CuffError::what()` still
renders message+hint only, with no source access. The snippet is built one layer up, in
`CuffEngine::execute()`/`run()`, exactly where the original source text is still in scope
when a `CuffError` is caught: `buildCaretSnippet()` finds the line via `loc.offset` (a
byte offset already kept in sync with the tokenizer's `line`/`column`, see
`ScanState.h`), and `renderErrorWithSnippet()` reconstructs the full message from the
error's own public fields with the snippet spliced in between message and hint, rather
than parsing `what()`'s already-flattened string. The caret's horizontal offset was
counted in **codepoints**, not bytes, because `column` was then byte-based (one UTF-8
continuation byte = one column) and a Korean/emoji/etc. string literal earlier on the
same line would otherwise push the caret roughly 3x too far right. (Superseded in v3.4.0:
`column` now counts characters and the caret is placed by display width; see item 42. And in v4.0.1 the report is drawn
as item 61 describes, with `buildSnippet()` in place of `buildCaretSnippet()`.) Regression test:
`tests/unit/error_snippet_test.cpp` (ASCII, UTF-8-alignment, and a runtime-error case).

An error inside an f-string's `{...}` used to report line 1 of the *fragment* (the
expression text is tokenized on its own, so its positions start over at 1:1), which the
snippet then rendered as the wrong source line. `LiteralParser::parseEmbeddedExpression`
now pins every token location in the fragment, and any `CuffError` thrown while tokenizing or
parsing it, to the f-string literal's own location, so the snippet shows the line the
f-string is on (the caret sits at the literal's start, not at the exact column inside the
braces — the fragment has no reliable mapping back once escapes have been decoded).
Two extra cases in `error_snippet_test.cpp` cover this.

## 30. `DLC:filesystem`

Real local file access: `file_exist`, `file_size`, `file_read`, `file_readlines`,
`file_write`, `file_add`, `file_remove` (`registerFilesystemDLC`, `engine/dlc/FilesystemDLC.h`).
Every path is resolved relative to, and confined inside, the exact same sandbox root
`use ... from` module imports already use (`Interpreter::moduleRoot_`, i.e.
`CuffEngine::Options::rootDir` or the script's own directory) — there's no separate,
filesystem-specific root to configure. `isInsideRoot()` (the containment check module
loading already had) moved from a private `Interpreter` method to a shared
`engine/common/PathSandbox.h` so both features use the identical check rather than two
copies that could drift. An absolute path, or a relative path that escapes the root
(`../../etc/passwd`), is rejected with a new error, `FilesystemAccessDenied` (E5-008),
*before* touching the filesystem — a script trying to reach outside its sandbox is worth
surfacing loudly. An ordinary OS-level failure once a path clears that check (file
doesn't exist, permission denied) is reported the quiet way each function's own contract
promises (`empty`/`false`), not by throwing — `file_exist()` is how a script is expected
to check first. `file_read`/`file_readlines` check the file's stat'd size against the
engine's normal string-size ceiling *before* allocating or reading anything (rather than
slurping the whole file first and rejecting after), so an oversized file on the sandboxed
filesystem can't force an oversized allocation just to get rejected. New host controls,
mirroring `DLC:network`'s existing shape exactly: `CuffEngine::Options::filesystemEnabled`
(default true) / `--no-filesystem`. See `SECURITY.md`'s "DLC:filesystem" section for the
full trust-boundary discussion. Regression tests: `tests/cases/libraries/dlc_filesystem.cuff`
(success paths, self-cleaning), `tests/errors/libraries/dlc_filesystem_disabled.cuff` (E5-005),
`tests/errors/libraries/filesystem_sandbox_escape.cuff` (E5-008).

## 31. DLC function naming convention (`library_verb`)

Every DLC function name (except the ones noted below) now carries its library as a
prefix — `sqrt` → `math_sqrt`, `upper` → `str_upper`, `sort` → `list_sort`, `now` →
`time_now`, `random` → `random_float`, `choice` → `random_choice`, `keys` → `map_keys`,
`get`/`post` → `network_get`/`network_post`, and so on (see the table in item 9 for the
complete mapping) — matching the `file_*` shape `DLC:filesystem` (item 30) introduced.
Reasoning: before this, a script reading `sort(x)` or `get(url)` had no way to tell which
`use`d library it came from without cross-referencing every `use` line, and two libraries
registering the same bare name (all of them share one flat `natives_` map) could silently
shadow each other with no warning. Three exceptions, deliberately not renamed:
`length`/`contains`/`index_of`, which are intentionally polymorphic across str/list/map
(registered identically under all three — see item 11) and would lose that "works on
anything" property if split into `str_length`/`list_length`/`map_length`; and
`to_json`/`from_json`/`to_number`/`to_str`/`to_boolean`, whose names already encode
their domain and direction without a prefix. **This is a breaking rename** — every
example, test, and doc snippet using the old bare names was updated in this repository,
but any script outside it needs the same mechanical find-and-replace per function.

## 32. `loop match` removed (see item 7)

This item described the same removal as [item 7](#7-loop-match-removed). It is kept so that the numbers of the other items,
which other documents cite, do not change.

## 33. Async: reasoned decision not to add OS threads, plus a light pass

The brief for this release asked for "real" async concurrency and left the choice between
non-blocking I/O and multithreading — and the resulting thread-safety work — to be
decided here. The two honestly available options, given this is a recursive tree-walking
evaluator with no coroutine/continuation support (no way to suspend a call mid-statement
and resume it later on the same native call stack):

1. **OS threads**, with a GIL-style lock serializing all interpreter execution and
   released only around a queued task's raw blocking socket I/O — the only way to get
   genuine wall-clock overlap between multiple queued tasks' network calls without a
   deeper rewrite. This was fully designed (thread-local per-call-stack frame state to
   stop concurrently-running tasks from corrupting each other's `pure`/`returnable`/
   call-depth bookkeeping; a FIFO-preserving spawn order so scripts with no I/O keep
   today's exact sequential output; exception propagation across worker threads).
2. **Leave the current cooperative model as-is** and be transparent about its actual
   shape rather than overselling it as concurrency it doesn't have.

**Decision: option 2.** Real, safe concurrent execution fundamentally needs either OS
threads or turning the evaluator into a resumable state machine; the latter is a rewrite
far beyond this change's scope, and the former is a permanent complexity and correctness
tax on every future change to `Interpreter.h` — every field on that class becomes a
question of "is this per-call-stack state that now needs to be thread-local", for a
feature (overlapping *network* I/O specifically, since that's the only thing in this
engine slow enough for overlap to matter) that most scripts written in this language will
never exercise. That tradeoff cuts directly against this language's own stated design
goals — simple, lightweight, easy to reason about — more than any other single change in
this release; see the more general version of this argument given directly to the user
alongside it. **What "async" means here remains unchanged and is now documented as such
rather than implied otherwise**: `f()` on an `async` function queues it; the queue drains,
strictly in FIFO order, once the top-level script's synchronous code finishes (self-queued
tasks included, see `examples/09_async.cuff`); `await f()` runs it immediately,
synchronously, and returns its value. This is cooperative scheduling, not concurrency —
useful for controlling *when* code runs relative to the rest of the script, not for
making two things run at the same wall-clock time.

A later, smaller pass over this same area (after the architectural question above was
already settled) found two real, if minor, bugs and locked in two behaviors that were
already correct but untested:
- Two error hints quoted the wrong keyword — `'set async function NAME(...) do:'` and
  `'set returnable function'` — when the actual declaration keyword is `func`, not
  `function` (`throwAwaitOnNonAsync`, `throwReturnInVoidFunction`). Fixed; these are the
  only two spots that quoted the syntax literally rather than using "function" as the
  English word for it.
- An error thrown by a queued task now has a regression test confirming it stops the
  drain the same way an error mid-script stops synchronous execution — tasks queued after
  the failing one don't run (`tests/errors/functions/async_error_stops_queue.cuff`) — this was
  already the behavior (an uncaught exception simply unwinds out of `drainTaskQueue`), just
  previously unverified by a test.
- Self-queuing chains (a queued task queuing another queued task queuing another, `A` →
  `B` → `C`) already drained correctly in the documented FIFO order; now has a permanent
  regression test (`tests/cases/functions/async_self_queue_chain.cuff`).

## 34. `NativeFunctions.h` split into `engine/dlc/`

Every DLC's implementation used to live together in one 1,748-line
`engine/interpreter/NativeFunctions.h`. Split into `engine/dlc/`, one file per
library (`MathDLC.h`, `StringDLC.h`, `TimeDLC.h`, `RandomDLC.h`, `ListDLC.h`, `MapDLC.h`,
`ConvertDLC.h`, `NetworkDLC.h`, `FilesystemDLC.h`, `JsonDLC.h`), plus `DLCCommon.h` for
what several of them share: the `expectArgCount`/`expectNumber`/`expectStr`/`expectList`/
`expectMap`/`expectWhole` argument-checking helpers, `ensureStringSize`/`ensureItemCount`,
and the `textutil` UTF-8 namespace (used by both `StringDLC.h` and `JsonDLC.h`).
`NativeFunctions.h` itself is now ~100 lines: the always-on core builtins
(`registerBuiltins` — `print`/`input`/`type_of`, no `use` needed) and `registerDLC()`,
the single dispatcher every `use DLC:name` calls into, which now just `#include`s all
eleven files. `nativeLength`/`nativeContains`/`nativeIndexOf` (the three polymorphic
functions shared across str/list/map, see items 9 and 31) live in `DLCCommon.h` rather than
being duplicated per file, for the same reason they were never split by library to begin
with. Every new file compiles standalone (checked by hand, one `#include "X.h"` +
empty `main()` per file) rather than silently depending on include order from whatever
happened to be pulled in first — the kind of hidden coupling splitting a file is supposed
to remove, not just relocate. Purely a file-organization change: no declaration moved
namespace, gained a new name, or changed behavior, and the full suite (unit tests,
`tests/cases`, `tests/errors`, `examples`) passes unchanged before and after.

## 35. `use DLC:a, DLC:b` — several libraries in one statement

`use DLC:math, DLC:string, DLC:convert` loads all three; one `use` per line still works and
gives the same result. `UseStmt` now carries `dlcs` (a list of `{name, loc}`) for the DLC form —
each name keeps its own location so an unknown library in the middle of the list (`E5-004`) is
pointed at directly — and `name`/`path` only for the `use X from path` form. `ImportParser`
requires every item to repeat the `DLC:` prefix (`use DLC:math, string` is a syntax error, since a
bare `string` is indistinguishable from a module name), and gives a specific message for a
dangling comma and for a forgotten comma (`use DLC:math DLC:string`; without that check the
second `DLC` would parse as the start of a new statement and fail with a confusing `unexpected
token ':'`). `language.md` section 9.1 requires a `use` statement to stay on a single line, so a list cannot be
continued onto the next line — separate `use` lines are the multi-line form.
Tests: `tests/cases/libraries/use_multiple_dlcs.cuff`, `tests/errors/modules/use_multiple_*.cuff`.

## 36. Typed function parameters

`set func add_num(number n1, number n2) do:` — each parameter is `name` or `type name` with
`number`/`str`/`boolean`/`list`/`map`/`match`; typed and untyped can be mixed. `FunctionDecl` gets
`paramTypes` (parallel to `params`, `ParamType::Any` = untyped) and `hasTypedParams`; the call
path only does any checking when `hasTypedParams` is true, so untyped functions pay one
predictable branch. `Interpreter::checkParamTypes` runs in `evalCall`/`invokeAwaited` *before*
dispatch — for an `async` function that is before queueing, so the error points at the call
rather than surfacing later when the queue drains. A mismatch is `ParameterTypeMismatch`
(`E4-030`), reported in the caller at the argument that does not fit (item 84; before, at the call's name). `empty` passes every type, matching `set`'s rule, since a
failed `find`/`file_read` returning `empty` should be something a function can receive and
handle. A type keyword counts as a type only when a name follows it, so `(number)` and
`(number, x)` stay legal untyped parameters named `number`. Arity is still checked separately,
by `callUserFunction`. Tests: `tests/cases/functions/typed_parameters.cuff`,
`tests/errors/functions/parameter_type_mismatch*.cuff`.

## 37. Performance pass: measured, mostly nothing to change

Benchmarks (`fib(30)`, a 3M-iteration loop, 1M user-function calls, string/list/map work,
f-strings, a 66k-line script) against the original codebase: this release's engine is at parity
(fib 449→429 ms, everything else within noise), so none of the semantic changes above cost
speed. Then looked for real wins: no profiler beyond `gprof` was available and its profile was
flat (`evalExpr`, `evalBinaryOp`, scope lookup), consistent with the earlier notes (21, 24) that
the tree-walker is near its floor. Tried and **not adopted**: profile-guided optimization
(0–4%, inside run-to-run noise, and it needs a two-step build), `-O2` instead of `-O3` (same),
static `libstdc++` (startup 2.2→1.7 ms, but the binary grows 2.4×, against "light as a
feather"), dropping `-fstack-protector`/`_FORTIFY_SOURCE` (≈0–8%, not worth weakening a
sandboxing interpreter). A broad micro-suite (200k-element sort, unique, split of 150k
parts, replace/find/count over 850 KB, 50k-object JSON round trip, 50k-key map) found no
quadratic outlier. **Adopted:** stripping the release binary (`-s`, 1.18 MB → 670 KB, no speed
change; skipped on macOS where Apple's linker ignores it with a warning).

## 38. `tests/run.ps1` fixes

The first `run.ps1` used `ProcessStartInfo.ArgumentList`, which does not exist on .NET
Framework, so on Windows PowerShell 5.1 (the default on Windows) every test died with a
null-method error. Rewritten to build the argument string itself (CommandLineToArgvW quoting),
and fixed along the way: output is decoded as UTF-8 (the OEM code page garbled Korean output,
failing every diff); `\r\n` is normalized before comparing; stdin is closed so `input()` sees
EOF instead of waiting for the timeout; g++ is run through the same helper instead of `& g++ 2>`
(under `$ErrorActionPreference='Stop'`, 5.1 turned any compiler warning on stderr into a
terminating error), with a 600 s build timeout instead of 10 s; the unit tests link with
`-lws2_32` and an 8 MiB stack on Windows, as `Makefile.win` does (without them
`limits_test.cpp` could not link, or overflowed Windows' 1 MiB default stack); and the binary
name is `cuffc.exe` on Windows, `./cuffc` elsewhere, so it also runs under PowerShell 7 on
Linux/macOS. Still not executed on a real Windows machine — none was available here.

## 39. Comment cleanup in `engine/`

Of the 657 comment blocks in `engine/` (1,534 comment lines out of 12,529), about 90 short
ones remain (92 lines out of 11,247). What stays is what the code can't say itself:
lifetime and ordering invariants (`Environment` is stack-local and referenced by raw pointer; the
module AST must outlive its functions), platform quirks (`windef.h` macros, Emscripten's shadow
stack, `SIGPIPE` handling, `pthread_get_stackaddr_np`), stack-safety limits, the reasoning behind
non-obvious checks (zero-width regex guard, codepoint-boundary matching, ASCII-only case
folding, "a local binding always wins over a `global` bridge"), and the public option fields in
`CuffEngine::Options`. Longer explanations that used to live in comments are in this file and in
`language.md`. The cleanup was mechanical and checked mechanically: a string/char-literal-aware
scanner located comments, the preprocessed output of `main.cpp` was compared before and after
(identical once whitespace is ignored, so only comments and blank lines changed), every string and
char literal was compared byte-for-byte, and the build plus the full suite pass unchanged.
`main.cpp`, `wasm/bindings.cpp` and `tests/` were left as they were.

## 40. A function no longer sees globals without a `change x to global` bridge

**The bug.** `Environment::resolve()` walked the scope chain up to the function scope and then,
when nothing was found, fell back to the real global scope. So a function could *read* any
global, and — worse — `change g to 99` inside a function silently overwrote the global with no
`global` declaration at all, which made `change g to global` pointless (`language.md`, section 7 "Scope",
says that is how you reach a global from a function).

**The rule now.** A function scope resolves only its own locals (and the block scopes inside it)
plus the names it bridged with `change x to global`; everything else is unresolved. This
applies to reads, to `change`, and to collection statements (`add`/`remove`/`change x[i]`), and
to constants as much as to variables — there is no read-only exemption for `constant` globals.
A local declared with `set` still always wins over a bridge of the same name (item 27). Top-level
code and the block scopes inside it are unaffected, since they live in the global scope itself.

**Errors.** `Interpreter::throwUnresolved()` is the one place that reports an unresolved name.
If the name exists as a global and the running function has not bridged it, the message says so
and hints at `change <name> to global`, instead of a bare "undefined variable"
(`UndefinedVariable`, E4-001, still recoverable with `or_else`). Inside a `pure` function the
same situation raises `PureFunctionGlobalAccess` (E4-027) exactly as before — a pure function
cannot bridge, so it can never reach a global — which is why the three
`look.owner == &globalEnv_` checks from item 25 are gone: they could no longer fire.

**Knock-on changes.** `examples/lib/greetings.cuff` reads a
module-level constant, so it begins with `change <NAME> to global` (`global <NAME>` in 4.0.0). Module functions follow
the same rule as any function (item 8).

**Tests.** `tests/cases/functions/global_bridge_required.cuff` (read/write/collection op blocked without a
bridge, allowed with one, local shadowing, the global untouched afterwards) and
`tests/errors/functions/global_read_without_bridge.cuff` / `global_write_without_bridge.cuff` (E4-001).

### Other fixes in the same pass

- **HTTP chunked bodies could exceed the response cap.** The chunk-size check added the declared
  size to the bytes received so far, so a hostile `ffffffffffffffff` chunk size wrapped around and
  passed; the client then buffered everything the server sent until the 15 s deadline (measured:
  642 MiB against an 8 MiB cap). It now compares against the remaining budget, so the response is
  rejected immediately. (No automated test: it needs a live hostile server.)
- **`http://[::]/` bypassed the private-address block.** On Linux the IPv6 unspecified address
  connects to the local host, but `isPrivateOrLoopback()` only blocked `::1`. `::` is now blocked
  too (`tests/unit/dlc_guards_test.cpp`).
- **`file_remove` also deleted empty directories** (`std::filesystem::remove` does both). It now
  removes regular files only, matching `file_exist()` and the language reference.
- **`[int]` could match a bare `+` or `-`.** Its backtracking tried lengths down to 1, which is
  just the sign, so `"+5" is "[int][one:5]"` was true. It now always keeps at least one digit.
- **An error at the very first character of a file lost the first character of the quoted source
  line** and put the caret at the end of the line. `buildCaretSnippet()` computed the line start as
  `0 + 1` when the offset was 0 (`tests/unit/error_snippet_test.cpp`).
- **An unexpected non-ASCII character was reported as its first byte alone**, which is not valid
  UTF-8, so a diagnostic about a Hangul identifier came out garbled. The whole character is shown now.
- `list_join()`'s error told users to call `convert:to_str()`, a form that no longer exists; it says
  `to_str()`.
- Dead code removed: the unused `KeywordClassifier` class (its `keywords_` member was declared but
  never defined; `KeywordClassifierImpl` is now simply `KeywordClassifier`), an f-string brace
  counter in `StringScanner` that nothing read, and a stale comment. `cuffsh` gained the
  `--no-filesystem` flag that `cuffc` already had.

### Performance check

Re-measured against the previous build (`fib(30)`, a 3M-iteration loop, string/list/map work,
regex in a loop): everything is at parity, and calling a function that bridges a global got about
35% faster, because a lookup no longer falls through to the global scope. One outlier turned up:
`remove <key> from <map>` re-hashed every later key after each removal (about 3 ms per removal on
a 60,000-key map). It now shifts the stored positions by walking the index when many keys move,
and still re-indexes only the tail when few do, so removing the last key stays O(1) — roughly
2× faster for removals near the front. It is still O(n) per removal, because a map keeps its keys
and values in dense, insertion-ordered vectors that a dozen call sites read directly; making
removal O(1) would mean tombstones and touching all of them (`tests/cases/collections/map_remove_reindex.cuff`
pins the ordering behavior either way).

### Regex: a digit run after a literal is text, not a count

`applyQuantifier()` used to read a run of digits after *any* atom as an exact repeat count, so
`"v2"` meant `v` twice, `"abc123" is "abc123"` was false, and `"010-[num]4-[num]4"` — the
phone-number example in `language.md` and `patterns.md` — began with `0` repeated ten times and could
never match a real number. A digit run is now a count only after an atom that consumes characters:
a bracket token or set, `[one:...]`, a group or a named capture. After a plain or escaped literal
(`RNode::isLiteral`) or a zero-width anchor (`[start]`, `[end]`, `[edge]`) it is ordinary text.
`+`, `*`, `?` and `~M` still apply after literals, exactly as before. The price is that a literal
digit straight after a token reads as part of the count, so four digits then a `5` is
`[num]4[one:5]`. A pattern that relied on a literal followed by a count (`ab2` for `abb`)
changes meaning; that form was never documented. Tests: `tests/unit/regex_test.cpp` and
`tests/cases/text/regex_literal_digits.cuff`.

### Verifying with sanitizers

```bash
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
g++ -std=c++17 -O1 -g $SAN -o cuffc-asan main.cpp
ASAN_OPTIONS=detect_leaks=0 CUFFC=./cuffc-asan UNIT_FLAGS="-O1 -g $SAN" bash tests/run.sh
```

With leak detection off the whole suite is clean under ASan + UBSan (no memory errors, no
undefined behavior). With leak detection on, the only reports are the deliberate reference cycles
in `tests/cases/values/value_semantics.cuff` and `tests/unit/limits_test.cpp` (item 11), which is why
the command above sets `detect_leaks=0`.

## 41. Extension points and portability

**One row per DLC.** `dlcTable()` in `engine/interpreter/NativeFunctions.h` is the only list of
`use DLC:<name>` libraries. `registerDLC()` walks it, and the "unknown library" hint is built from
it, so adding a library means writing its header, including it there and adding one row — no
`if` chain and no second list of names to keep in sync. Host settings that a library reads when it
loads travel in `DLCOptions` (one member per library that has any).

**How a host flag reaches a library.** `CuffEngine::Options` (the public, flat API that `cuffc`,
`cuffsh` and the WASM bindings fill in) → `Interpreter::Config` → `DLCOptions`, built in
`Interpreter::execUse()` → the library's own options struct. The first two stay flat on purpose:
they are what the CLI and the bindings already set, and nesting them would break those callers.
A new host-controlled library therefore needs its own options struct, a `DLCOptions` member, a
`Config` field, one line in `execUse()`, and a `CuffEngine::Options` field with its copy line —
six small edits in four files, all compiler-checked.

**Leaving out the socket client.** Building with `-DCUFF_DISABLE_NETWORK`
(`make EXTRA_CXXFLAGS=-DCUFF_DISABLE_NETWORK`, or the same variable for `make wasm`) drops
`engine/net/HttpClient.h` and its platform headers (`getaddrinfo` is no longer imported). `use
DLC:network` still loads, and `network_get`/`network_post` fail with `DLCFeatureUnavailable`
(E5-005), the same error as when a host turns the library off at run time. The four
`tests/errors/libraries/network_*.cuff` cases test the client itself, so they are expected to fail in such a
build; everything else passes. The default builds, WASM included, are unchanged. `DLC:filesystem`
has no such switch: it needs only `std::filesystem`, which module loading uses anyway.

**UTF-8 paths.** A path that comes from a script (`use ... from <path>`, `<name>.cuff`, and the
argument of every `file_*` function) is converted with `std::filesystem::u8path()`. Plain
construction would read the string in the ANSI code page on Windows and garble non-ASCII names,
Hangul included. Strings the host passes in (`scriptDir`, `rootDir`) are used as given — encoding
them is the host's job. `u8path` is deprecated from C++20 on, so keep `-std=c++17` (the Makefiles
do) or replace it with the `char8_t` constructor when the project moves up.

**Considered and left alone**, because each one reaches into every library or every statement
kind: giving native functions a context parameter so `print`/`input` could use host-supplied
streams (the WASM host gets them through Emscripten's `print`/`stdin` callbacks instead), generating the token enum, its names and
the keyword table from one macro list, and a visitor over the AST in place of the per-kind switches
in the parser, `ASTPrinter` and interpreter. `docs/contributing/extending.md` lists exactly which files each
kind of addition touches.

## 42. v3.4.0: error locations, source attribution and the front ends

Five defects shared one cause, that an error's location is only meaningful together with the
text it points into and a rule for where it sits.

- **A statement that stopped early was reported on the line after it.** `NEWLINE` was
  located at the start of the next statement. It is now located at the end of the statement
  it finishes (`Tokenizer::tokenize`, `endOfStatement`), and the closing `DEDENT`/`EOF`
  tokens sit at the end of the last statement instead of on an empty line past it. A missing
  `end` says where the block opened (`ParserCore::consumeEnd`).
- **An error in an imported file was drawn from the importing file.** `SourceRef`
  (`common/SourceText.h`) names the text a location points into. The parser stamps every
  function with it; an error that leaves a function body or a module's top-level code is
  given it (`CuffError::attachSource`); `Session::run` gives the entry's own to the rest.
  The same mechanism fixes a function from an earlier shell entry failing during a later
  one, and gives `E5-002` the module's own position and line (`CuffError::related`).
- **`column` counted bytes.** It now counts characters, so the headline agrees with the
  caret on any line. `offset` stays a byte offset. A unit test checks that line, column and
  offset agree for every error over a corpus and its mutations.
- **The caret ignored tabs and wide characters.** `buildCaretSnippet` copies tabs into the
  padding and uses display widths; the width tables moved from `cli/Width.h` to
  `engine/common/Width.h`.
- **A UTF-8 byte order mark was rejected** by `cuffc` (the shell stripped it itself). The
  tokenizer now skips it, and the shell's own `stripBom` is gone.

- **An error inside an f-string's braces was reported at the start of the f-string.** The expression is
  parsed from a fragment and every token was pinned to the literal's location, so a failing call in
  `f"... {fib(10)}"` put the caret under the `f`. Positions are now mapped back to the program through a table
  of where each decoded character came from (item 42's `SourceRef` mechanism supplies the text); see
  [source locations](source-locations.md).

Also found on the way: text left over inside an f-string's braces (`{n 2}`) was silently
ignored, and is now `E2-001`; `cuffc` accepted unknown options as file names; a file was read
in text mode on Windows, which translates line endings and stops at a Ctrl+Z byte.

**The shell follows the engine.** `cuffsh` used to parse, run and format errors itself,
duplicating `CuffEngine`, so every change to the report had to be made twice (the caret, in
fact, was added to one and not the other). The pipeline is now `parseProgram()`, a `Session`
runs pieces of source and returns finished reports, `CuffEngine::Options` is the interpreter's
own `Config`, and the engine's command-line flags are parsed in one place
(`EngineOptionsCli.h`). `CuffEngine::execute` no longer returns the syntax tree it ran; nothing
used it. `docs/internals/architecture.md` describes the result.

## 43. v3.4.0: limits that contradicted each other

Measuring the limits against each other, three promises turned out not to hold:

- **The expression limit was larger than the evaluator could honour.** The parser accepted
  chains up to the limit, but evaluating one by recursion used about 800 bytes of stack per
  term, so a chain just under the limit failed with `E4-017`, and which length failed depended
  on the platform's stack. Chains of binary operators, indexing and slicing are now evaluated
  iteratively above a small height (`Interpreter::evalSpine`), so the limit no longer depends
  on the stack. Raising or lowering a number would have left the problem in place.
- **A deep tree could crash a small thread when it was merely freed.** The default destructor
  recursed once per node; a chain at the limit overflowed a 256 KiB stack after parsing
  succeeded. `Expr::~Expr` now takes a tall tree apart iteratively.
- **A configured stack budget was trusted.** `Config::stackBudgetBytes` larger than the thread's
  real stack turned runaway recursion into a segmentation fault. `Interpreter::planStack`
  now clamps any budget to what exists.

Related: `NameInterner` was an unsynchronised process-wide table, so the documented "one Session per
thread" was a data race (ThreadSanitizer reproduces it); it is now locked. `Interpreter::run` now
empties the `async` queue when an error leaves it, which a one-shot `cuffc` never noticed but a shell
(or any host that keeps a `Session`) did: calls queued after the failing one ran at the next entry.

The relationships that matter are now `static_assert`s at the end of `Limits.h`, the limits page is
generated from the comments above each constant, and `tests/unit/limits_test.cpp` covers long chains
under a tiny budget, the stack plan, and a real small thread.

## 44. v3.5.0: `and`, `or`, `%` and `**`

The language had no way to combine conditions except nesting `if`, and no remainder or power operator. The additions
follow the common spelling of other languages, and where the language already had a rule for the same thing they use it
rather than a second one.

- **`and` / `or` are binary operators on the existing `BinaryOp` node** (`BinOp::And`, `BinOp::Or`), with `&&` and `||`
  scanned to the same two tokens, so the parser and the evaluator have one form of each. They sit below `!` in the
  precedence chain (`or` < `and` < `!` < comparison), the order Python uses, so the meaning of `!x is 3` did not change.
- **The result is a `boolean`, not one of the operands.** `!`, `is` and the comparisons already produce booleans, and a
  declaration such as `set boolean ok to a and b` has to hold whatever the operands were. Choosing a default value is the
  job of `or_else`, which keeps `or` from reading as a second, different error-recovery feature.
- **The right operand is evaluated only when needed.** `evalLogical` is called from both `evalBinaryOp` and the iterative
  `evalSpine`, so a chain of hundreds of `and`s stops at the first decision exactly as a short one does, on a small stack
  too (`tests/unit/limits_test.cpp`).
- **`%` takes the sign of the divisor, like `math_mod`.** C, Java and JavaScript give the remainder the sign of the
  dividend; Python and `math_mod` (older than the operator) give it the sign of the divisor. Having `-7 % 3` and
  `math_mod(-7, 3)` differ would be the worse inconsistency, and a non-negative result suits the 1-based, wrap-around
  index arithmetic the language is used for. The two agree for non-negative operands, which is most programs.
- **`**` is `math_pow`.** Both call the same function (`common/Arithmetic.h`: `floorMod` and `power`), so results and
  refusals cannot drift apart: zero to a negative power is `E4-006`, a negative base with a fractional exponent or a result
  too large to represent is `E4-025`. `**` binds tighter than a unary `-` on its left (`-2 ** 2` is `-4`), takes a unary
  operand on its right (`2 ** -1`), and groups to the right. A long right-leaning chain is bounded by the parser's depth
  guard (`E2-008`) like a long run of `!`.
- **The expression parser did not get deeper per nesting level.** Every level of nesting passes through each function of
  the expression chain, and the parser's stack budget (`kParseStackBytesPerLevel`) was sized against the sanitizer builds,
  where 512 nested parentheses used all of it. Giving `or`, `and` and `**` a function each cost about 1 KiB per level there
  and `limits_test` (`480 nested parens`) failed. So they are parsed by functions that are on the stack only when the
  operator occurs (`parseLogicalRest`, `parsePowerRest`), and nodes are built by two small functions (`binary`, `unary`)
  that keep their temporaries out of the chain. The chain now takes less stack per level than before (4.3 KiB instead of
  4.6 KiB under `-fsanitize=address,undefined`). A new level in this chain has to be measured the same way
  (`-fstack-usage`).
- **`==` and `!=` are still absent.** `is` already means equality, with a pattern test when a string literal stands on the
  right (`language.md` section 4.4). A second equality operator would either repeat that special case or silently differ
  from it, and `is` / `is not` read the same in every context.

`and` and `or` are reserved words and, unlike `not` or `count`, are never usable as names, which is what `if` and `is`
already are. A program that used either as a variable name has to rename it. A lone `&` or `|` is a syntax error that
names the doubled spelling, as `=` names `to`.

## 45. v3.5.0: exceptions through frames that have a frame pointer, on Windows

On Windows with GCC (MinGW-w64, `x86_64-w64-mingw32`) a program built with `-O2 -flto` or `-O3 -flto` crashed with an
access violation whenever an error was thrown inside a user function and caught further out: every `or_else` around a
failing call, and every error report from inside a function. The same program was correct on Linux and macOS, and on
Windows at `-O1`, which is why nothing but the Windows job noticed.

The cause is not in the interpreter's logic. `stackPointer()` used `__builtin_frame_address(0)`, which makes GCC give each
function that inlines it (`execStatement`, `evalExpr`) a frame pointer. For such a frame GCC saves `xmm6`-`xmm15` with
`movups %xmm6, -N(%rbp)` and describes the slot to the SEH unwinder relative to the stack pointer after the frame was
allocated, while the unwinder, which has a frame register, reads it relative to the frame register. So an exception passing
through the frame returned `xmm6`-`xmm15` with whatever was on the stack. Those registers are callee-saved, and the
compiler had kept a constant 0 in `xmm6` across the call in `callUserFunction`; the cleanup after the throw used it to
empty the function's variable list, and the destructor then walked a vector of garbage. A 20-line program reproduces it
(a function using `__builtin_frame_address(0)` and `xmm6`, a caller that checks `xmm6` after a `catch`) with GCC 13 as well
as 16, so it is a toolchain defect that the engine's code merely triggered.

`stackPointer()` now takes the address of a local variable on Windows, which needs no frame pointer; the other platforms
keep `__builtin_frame_address`. No build flag was changed. The fix was found by building the Windows binary with a MinGW
cross compiler and running it under Wine (the method `docs/contributing/testing.md` recommends), and the failing set is
exactly the tests that throw inside a function. Engine code that can sit between a `throw` and its `catch` should not
force a frame pointer on Windows by other means either (`alloca`, variable-length arrays, over-aligned locals,
`-fno-omit-frame-pointer`).


## 46. v4.0.0: one kind of target for `change`, `add` and `remove`

3.x had three ways to write into a collection (`change x[i] to v`, `replace x[i] to v`, and `add v to x` that could only name
a plain variable), and a field of an object would have been a fourth. 4.0.0 has one rule: the target is a *place*, a name,
`self` or a `.name` of a `with` block followed by any number of `[expression]` and `.name`. `change`, `add` and `remove` all
take one, and `add 5 to grid[1]` appends to the inner list as `change grid[1][2] to 0` changes an item.

`replace NAME[i] to value` is removed, because `replace` is now a text function and the statement was a second spelling of
`change`. The one silent change is `add X to NAME[i]` and `remove X from NAME[i]`: in 3.x the target ended at the name and
the `[i]` that followed was read as a list by itself, which was never useful; now they apply to the element `NAME[i]`. A
program that has the old form usually fails with `E4-005` (the element is not a list), so the mistake shows up at the first run.

A function reaches variables of the program with `global x`, a statement before the names are used, instead of
`change x to global`, which read as an assignment and could not name several variables. `global` stays a word that may also
be a name, like `add`, `to`, `in`, `not` and `from` (the soft keywords, item 53).

## 47. v4.0.0: classes are declared at the top level and are hoisted

A class is a declaration, not a statement: it appears only at the top level of a program or a module, and every class and
function of a file is known before its first line runs. A class can therefore be used above its declaration and two classes
can refer to each other, which is the same rule functions already had. A class inside a block or a function is `E4-036`,
raised by the parser (it is a question of where the text stands). The mistakes in the shape of a class (`E4-032`, `E4-037`,
`E4-038`, `E4-039`, a constant field with a lower-case name `E4-004`, and the limits of item 57) are raised when the classes of
a file are registered, before any statement runs, so a mistake in a class shows up even if the code that uses it never runs.
The errors about use (`E4-031`, `E4-033`, `E4-034`, `E4-035`, `E4-040`, `E4-041`) are raised where the use is.

Class names start with an uppercase letter (`E4-039`) so that a type name in `set Point p to Point(1, 2)` and a call of a
class cannot be confused with a variable or a function, and so the type position can accept any word that starts with a
capital as a class without reserving every class name as a keyword. A class may not be named like a function, another class
or a built-in (`E4-038`). Declaring a class twice in one run is `E4-038` as well; a `cuffsh` session is the exception (item
59).

The table of classes belongs to the `Interpreter` object, not to the process. Two interpreters on two threads can declare a
class with the same name without seeing each other, and the threads test now defines classes and makes objects on every
thread. The engine gains no static state of its own for classes.

## 48. v4.0.0: fields, and why a constant field is writable only in `init`

A field is declared with a type and a starting value, `set number count to 0`, in the class body. The starting value is
evaluated for each new object, in the order of the declarations, before `init` runs, so `set list items to []` gives every
object its own list. The type of a field is checked once, against its starting value when the object is made (`E4-020`),
as `set` checks a variable once; a later `change` of the field does not re-check it, as a later `change` of a variable does
not. Pinning the type of a variable or a field for its whole life is a possible later step, and would apply to both.

A `set constant` field must be written in capitals, as a constant variable must (`E4-004`, checked when the class is
registered; a lower-case constant field was accepted at first and the rule was added when the tests showed it). Its value is
fixed once the object is built: it can be written by `init` while the object is being constructed and by nothing after
that (`E4-003`). The alternative, a constant that is set at its declaration and never again, would make the usual case, a
constant that depends on an argument of the constructor, impossible; the alternative of allowing writes from any method
would make `constant` mean nothing.

## 49. v4.0.0: what `pure` means for a class

`pure` on a function meant "reaches no global variable and calls only pure functions" (`E4-027`, `E4-029`). A method has one
more thing to reach, the object, so `pure` on a method means: it may read fields and call pure functions and methods, and it
may not write a field (`E4-041`) or call anything that is not pure. A pure function can build an object only if the class's
`init` is pure (or the class has none), because building runs `init`; otherwise it is `E4-029` at the call of the class.

Allowing a pure method to read fields is deliberate. A "pure" method that could not look at `self` would be a function in
disguise, and the point of `pure` is that a call with the same fields and arguments gives the same answer and changes
nothing else, which reading permits and writing does not.

## 50. v4.0.0: `private`

`private` before a field or a method makes it usable only by the methods of the class that declares it. It is checked at the
use (`E4-034`) and is by class, not by object: one `Account` method can read another `Account`'s private field. A child
class does not get access to its parent's private members, which is stricter than a protected level would be and which
keeps the rule to one sentence. `private` is about who may name a member in the program, not about secrecy: `to_json` leaves
private fields out, the display of an object shows only the class name, and `copy()` copies every field, private ones
included, because it is the engine's own operation on the object.

## 51. v4.0.0: names inside a `with` block

`with obj do:` makes the members of `obj` reachable by their plain names and `.name`. The lookup for a plain name inside the
block goes, for each enclosing scope from the innermost out: the local variables of that scope, then the members of that
scope's `with` object, then the next scope out. A member is therefore found before a variable of an outer scope with the
same name, and a variable declared inside the block hides a member. The alternative, looking at all variables first and
members last, would mean a new global variable called `name` silently changed what a long-standing `with` block did.

`.name` always means a member of the innermost `with` object, so it is how a block says "the member, whatever variables
exist". A name that is neither a variable nor a member keeps its old error (`E4-001`), a method called by its plain name is
looked up the same way, and a `with` on a value that is not an object is `E4-035`. Unlike `if` and a loop, a `with` block
does open a scope: a variable made with `set` inside it is gone after `end`, so a name that meant a member inside the block
does not turn into a variable of the program afterwards.

## 52. v4.0.0: `Error` is a class written in CuffScript, and `fail` raises it

Errors the engine raises and errors a program raises used to be two things, only the first of which could be caught. Now
`or_else as err` binds an `Error` object in both cases, and `fail` raises one. `Error` has the fields `message`, `code`
(`"E7-001"` unless the engine filled it in), `line`, `column` and `hint`, an `init` that takes the message, and a `to_str`
that shows `[code] message`. It is not built into the evaluator: the engine registers a small class from a CuffScript
source string when an interpreter starts, so it can be extended (`class NotFound extends Error do: ...`), constructed and
displayed like any class, and the evaluator needs nothing special beyond `fail` and `or_else as`. It does not count against
the limit on classes (item 57).

`fail` takes a `str` (which becomes `Error(text)`) or an `Error`; anything else is `E4-005`. An error that was caught and is
raised again with `fail err`, with its message, hint and code unchanged, is raised as the original error: the same code, the
same line, the same snippet, and so an outer `or_else` or the command line sees what the first handler saw. If a handler
changed a field, the error that is raised carries the changed fields and the line of the `fail`. A subclass shows its class
name before the message, so `fail NotFound("x")` reports `NotFound: x`.

A raised program error is `E7-001`, a new category that `or_else` can catch like the runtime errors (`E4`, `E5`, `E3-1xx`).
The errors that cannot be caught stay so: the front end (`E1`, `E2`, `E3-0xx`), the resource limits (`E6`) and the engine's
own faults (`E9`).

## 53. v4.0.0: which words are reserved

4.0.0 reserves `class each extends fail isa matches private self skip super with` and keeps `and`, `or` and the old
words, 44 in all, and removes `returnable`. Everything the language can do without a word of its own stays a plain name:
the names of the types (`number`, `str`, `list`, `map`, `boolean`, `match`, `pattern`, `object`) are types only where a type
may stand and ordinary names everywhere else, which is why `set list list to [1]` and a parameter called `list` still work.
`add to in global not from` stay soft keywords, words that are keywords in their own position and names elsewhere,
because they were names in 3.x programs and making them reserved would break working code for little gain.

A member name after a `.` is read as a name whatever the word is, so `x.end` on an object without such a member reports
`E4-033` (the class has no field `end`) and not a syntax error in the middle of an expression. A field or a method of a class
cannot be *declared* with a reserved word, because there the parser expects a name.

## 54. v4.0.0: text functions, patterns as values, and `is`

The statements `find ... from`, `match ... from`, `replace ... in ... to`, `split ... by` and `count ... in` were five
statement forms with five orderings of the same three parts. They are now the functions `find(text, p"...")`,
`find_all`, `match`, `replace`, `replace_all`, `split` and `count`, always with the text first, like the functions of
`DLC:string`, so a program can pass the result to another function, use it in an expression and call it as a method
(`text.find(p"...")`, item 55). `find_all` and `replace_all` are the old `g` flag, which is gone because a flag that changes
what the function returns is a second function (a `g` after a pattern literal is `E2-001` with a hint that names them).

A pattern is a value with its own type, written `p"..."` with the flags `i` and `m` after the closing quote. The literal is
raw: its text goes to the pattern parser as written, so `\d`-style backslashes and the brackets of a pattern need no
doubling, and the only escape the literal interprets is `\"`. `pattern(text, flags)` builds one from a string at run time;
the optional second argument is the flags (`"i"`, `"m"`, `"im"`), which is an addition to the minimum the design asked for,
because without it a pattern built from user input could not ignore case.

`is` compares values and nothing else. In 3.x `text is "[num]4"` quietly became a pattern test when the right side held
pattern characters, so `name is "[x]"` meant two different things depending on what the string held. `matches` is the
pattern test: the left side must be a `str` and the right side a `pattern` (`E4-005` otherwise), and it tests the whole
text, as the old form did. Two patterns are `is` equal when their source and flags are the same, and objects are `is` equal
only when they are the same object. `IS` (case-insensitive) is gone; `matches p"..."i` says it.

`&&` and `||` are removed because `and` and `or` do the same, and two spellings of one operator only invite the question of
which one the project prefers.

## 55. v4.0.0: one table of methods for built-in values, and `copy`

`text.upper()` and `str_upper(text)` are the same call. Every library function whose first argument is the value it acts on
has an entry in one table (`engine/dlc/MethodTable.h`: the method name, the function it calls, the type of the receiver),
and the evaluator, `tools/introspect.cpp` (which fills the method column of the library pages) and the arity messages all
read it. The function form stays: it works without a method table, can be passed the result of an expression with no
receiver in front, and is what existing programs use. A method on a built-in value is allowed only when the library of the
function is loaded, so the method syntax cannot reach a function the program did not ask for.

An unknown method on a built-in value is `E4-033`, with a hint that says where methods come from (`add 'use DLC:string'`
when the library is not loaded). A call with the wrong number of arguments is reported by the library function behind the
method and counts the receiver: `s.upper(1)` says that `str_upper()` expects 1 argument and got 2. That wording is the least
clear part of the feature; the table has no argument counts of its own to say it better.

`copy(x)` is a core function and the method `x.copy()` on a list, a map and an object. A list, a map and an object are shared
when assigned, which is what makes `copy` needed. The copy is one level deep: a list that holds lists, or an object whose
field holds a list, shares the inner values with the original. For an object it makes a new object of the same class with the
same field values and does not run `init` again: the copy is what the original is now, not what its constructor would make
from the arguments. A deep copy is not offered because the language has no way to say how far it should go.

## 56. v4.0.0: removed spellings fail with a hint, and the changes that cannot

A program in the old syntax that still runs and does something different is the worst outcome of a syntax change, so every
removed spelling is an `E2-001` with a hint that says what to write: ``hint: use find(text, p"x")``,
``hint: write `func`; return works in every function``, ``hint: write `global x` ``, ``hint: use `matches p"y"i` ``, and so on.
Each has a case in `tests/errors` that checks the code and the hint.

Three changes cannot be turned into an error without making valid programs invalid, and are listed in the changelog as
behaviour changes: `add X to NAME[i]` (item 46), `text is "pattern"` meaning equality (item 54), and `E4-016`, which no longer
covers a `return` with a value in a function that was not `returnable` (there is no such function now) and means a `return
value` outside any function. The third is a code that used to be raised in a case that no longer exists; the changelog lists
all three so that an upgrader can search for them.

## 57. v4.0.0: limits for classes

Three limits keep the class table from growing without bound, all `E4-026`: a class may have at most 64 ancestors
(`kMaxInheritanceDepth`), a class at most 1,024 fields and methods together (`kMaxClassMembers`, counting inherited
ones), and a program, modules included, at most 4,096 classes (`kMaxClasses`). The built-in `Error` does not count against
the last, so a program has the same 4,096 as before it could use `Error`. A `static_assert` ties the depth limit to the
class limit, as item 43 does for the others. A method that calls itself without end stops at the call depth limit (`E4-017`) as a function does, because a method call
is a function call and takes the same budget.

## 58. v4.0.0: smaller decisions

- **`loop each` visits a snapshot.** It takes a copy of the list's items, the map's keys or the text's characters when the
  loop starts. A body that adds to or removes from the list it is walking changes nothing about what it visits and cannot
  invalidate the iteration; a key removed from a map during the loop is still visited.
- **A default parameter is evaluated at each call, in the function's own scope.** It can use the parameters before it
  and not the variables of the program (a `global` line is in the body, which runs after the defaults), and it is checked
  against the parameter's type when used (`E4-030`), not when the function is declared. The alternative, evaluating it once
  when the function is declared, would share one list between calls, the well-known trap.
- **The number of arguments of an `async` call is checked when the call is queued**, so a wrong call fails on the line that
  made it and not at the end of the program, where the error would point at nothing.
- **An object is displayed as `<ClassName>`** unless its class has a `to_str` method, which `print` and f-strings use. A
  class runs code to describe itself only if it chose to define `to_str`. `to_json` writes the public fields, parent class
  first, and `from_json` gives back a map, not an object, because JSON does not say which class it was.
- **`object` as a type** accepts any object, and a class name as a type accepts that class and its subclasses. `isa` is the
  test and its right side must be a class (`E4-031`), so `x isa Shape` is checked for typos at run time, not silently false.
- **A method is only reached by calling it.** `obj.method` without parentheses is `E4-040`, so there are no bound methods and
  the language still has no function values (a "method reference" would need them).

## 59. v4.0.0: classes in a `cuffsh` session

In a session each line is a program of its own and variables, functions and classes persist. A class may be declared again,
because the usual way to change a class in a session is to type the new version; the new declaration applies to objects
made from then on, and objects made earlier keep the version they were made from. Declaring the same name twice in one file
is still `E4-038`. The editor treats `class`, `with` and `loop each` as blocks when it decides whether an entry is complete.

## 60. v4.0.1: the body of a block is indented

`end` closes every block, so the tokenizer's indentation tokens were not needed to find where a block stops, and 4.0.0 let a
body start at the level of its header. The parser now requires the first line of a body that begins on a new line to be
preceded by an indent (`ParserCore::openBody`), and rejects a line indented deeper than the lines around it where no block
was opened (`skipBodyBreaks`). Both are reported as `E2-001`, like every syntax problem; `E1-004` stays reserved, because the
tokenizer's own check (`inconsistent indentation`) already uses `E2-001` and one code for all of them is simpler to look up.

Left alone on purpose: an empty body (`end` or `else` comes next), the one-line form, the lines of a bracketed list, map or
argument list (this rule does not look at them), and where `end` stands: it is not required to line up with its header.

## 61. v4.0.1: the shape of an error report

The report puts the message where the eye is, beside the marks, as `rustc` does:

```text
[E2-001] Syntax Error at line 1, column 5
  |
1 | set returnable func add(number a, number b) do:
  |     ^^^^^^^^^^ a function declaration does not start with 'set'

  hint: write `func`; return works in every function
```

The headline names the place and not the message; the gutter is as wide as the line number; `^` is written once per display
column of the token the error starts at, so the report needs no length from the code that raises the error. `tokenEnd` finds it
from the text: a name or number, a string with its `f` or `p` prefix, a two-character operator, or one character. The cost is
that an error about a whole expression is marked at its first token only.

The front ends still print `ERROR: ` in front of the first line, and nothing else changed for them. An error with no source line to
draw (one the host never gave text for) keeps the old single-line headline, message included, because the message has nowhere
else to go.

The same release put some locations on the part that is wrong instead of the start of the statement or the `(` of a call:
a call and a member access are reported at the name, an unknown class in `set` at the type word, a wrong value or a bad constant
name at the variable's name, and `change` of a variable that does not exist at that variable.

## 62. v5.0.0: one shape for declaring, assigning and binding

4.x had a different spelling and a different rule for each way of giving a name a value: `set TYPE NAME to v` declared,
`change PLACE to v` assigned, `loop repeat i to 1 ~ 3` and `loop each x in xs` bound a name with no type, `or_else as e` the
same, a parameter was `name`, `type name` or `name to default`, and six reserved words were allowed as names because 3.x
programs used them. Each rule was small and the sum was a language that had to be learnt a form at a time.

5.0.0 gives every name the same shape, `TYPE NAME`, wherever a name is bound:

| Where | Spelling |
| :--- | :--- |
| declaration | `[constant] TYPE NAME = value` |
| loop | `loop repeat TYPE NAME = a ~ b do:`, `loop each TYPE NAME in collection do:` |
| handler | `or_else as TYPE NAME do:` |
| parameter | `TYPE NAME [= default]` |
| field | `[private] [constant] TYPE NAME = value` |

and one spelling to store into something that exists, `PLACE = value`, for a variable, an item, a key and a field. `set`
and `change` are gone, and `to` is left only in `add x to place`. `=` always stores and never compares (`is` compares), so it
has one meaning, and a user is told only that "`=` stores a value", whether it creates the variable or replaces its value.

`loop repeat` takes any type that accepts numbers and checks it once before the first pass, because the range is a number by
construction and a check per pass would buy nothing. `loop each` checks the type against every element as it is taken, because
the elements of a list need not agree.

**How the parser tells a declaration from an assignment.** A statement is a declaration if it starts with `constant`, or with a
type word, a name and `=`. It is an assignment if it starts with a name, `self` or `.` and has a `=` outside brackets before
the end of its line. The two do not overlap, because a name followed by another name is never an assignment, and a type word
alone, such as `list`, is still an ordinary name wherever it is not followed by a name and `=`.

**The old spellings are errors with a hint** (`E2-001`): `set number x to 1` says to write the type, the name, `=` and the
value, and `change x to 2` says to write the name, `=` and the value. `E1-007` ("`=` where `to` is needed") is removed, since
`=` is now what is needed.

**Reserved words.** Every keyword is reserved. The six soft keywords of 4.0.0 (`add to in global not from`, item 53) existed
because 3.x programs used them as names, and that reason ended with the rewrite that 5.0.0 is; a rule with six exceptions costs
the reader more than it saves a program that has to be rewritten anyway. `set` and `change` are no longer keywords and can be
names; `at` is added, so there are 43.

**`remove`.** `remove at N from xs` removes by position and `remove V from xs` by value (or, from a map, by key). Item 6 made
a number mean a position, which made it impossible to remove the number `20` from a list of numbers without first looking it up
with `index_of`. A word for the position leaves the plain form free to mean the value for every type.

## 63. v5.0.0: a variable keeps its type, and `any` and `empty` are types

Item 4 chose to check a type once, at the declaration, so that the type in front of a variable said what the first value was
and nothing afterwards. Once every binder has a type (item 62), a name whose type is checked once and then ignored is the one
rule that does not fit: `number x = 1` followed by `x = "a"` would be accepted, and the type written on the line above would
be a comment. 5.0.0 makes the type mean what it says:

- A variable, parameter, field and loop variable keeps the type it was declared with, and every store checks it (`E4-020`).
  A class accepts its own objects and those of its children, `object` any object.
- `any` is a type that accepts every value. It is the escape hatch, and the only one: no nullable types, unions or generics were
  added, because each is a concept that a script writer would have to learn for a problem that `any` already solves.
  No value has the type `any`; only a variable, parameter, field or loop variable does.
- `empty` is a type with one value, `empty`. Item 4's exception ("every type accepts `empty`") is removed, because it is what
  made a `number` variable unable to be trusted to hold a number. The cost falls on three patterns: the result of `find` or
  `match`, which may be `empty`, is stored in an `any` variable; a field that is `empty` until it is set (the `next` of a linked
  list) is `any`; and `object o = empty` is `any o = empty`.
- A declaration whose expression fails and is recovered by `or_else` binds its name to `empty` before the handler runs, with
  the declared type. The handler may assign the variable, and if it does not, the variable holds `empty`. This is the one place
  a variable holds a value its type does not accept; the alternative, leaving the name undeclared, would make the handler's
  assignment an error and the code after the handler fail with an unrelated "undefined variable".

**Cost.** The type is a code (`any` is 0, a class is 16 plus its name id) kept in padding that the slot of a variable already
has, so a variable takes no more memory, and the check on a store is one comparison that `any` skips. Item 65 has the cost as
measured: 0% to 3.5% more instructions than 4.0.1 on the benchmark programs. The engine source grew by 8.9 KB (1.5%) and the
stripped binary by 8 KB (1%).

## 64. v5.0.0: one name, one declaration per function (`E2-010`)

With `TYPE NAME = value` declaring and `NAME = value` storing, a second declaration of a name in the same function is most
likely a typo, and under item 63 it would also be a way to change a variable's type without anyone noticing. It is a syntax
error: the parser keeps the names a function has declared, counting parameters, loop variables and the name of `or_else as`.

The check is on the text and not on the run. A name declared in a block (an `if`, a loop body, a handler, a `with`) is
forgotten when the block ends, so two blocks side by side may declare the same name, and a name can be declared again after the
block that held it. Every function, method and `init` starts with no names, and so does each entry of the shell and each module,
which are parsed on their own; in `cuffsh` a name can therefore be declared again in a later entry, and the new declaration
replaces the old variable.

Run-time scoping is unchanged (item 40 and the scopes section of the guide): a function has one scope, so a variable declared in
a loop or an `if` is still readable after it, and a declaration that runs again, as a loop body does, makes its variable afresh. A
declaration may still share its name with a `global` bridge, and the local wins, as before (item 27).

Block scopes were considered and refused. They would change what an existing program means (a variable made in a loop would
disappear after it), cost a scope per loop pass, and add a second set of rules to the guide, to solve a problem, the
accidental redeclaration, that a check on the text solves without touching the run.

## 65. v5.1.0: cost counted in instructions, and what a performance pass did not find

The first cost figures of item 63 were wall-clock times, best of 31 runs. The same binary run twice against itself differs by up
to 5% on a benchmark program, so a 4% to 7% difference between two builds says little, and it hid the real figure. Cost is now
counted in instructions executed (`valgrind --tool=callgrind`, each benchmark program at a tenth of its size; start-up is 2.9 M
instructions and a program is 9 M to 415 M), which gives the same number on every run.

Counted that way, 5.0.0 ran 8.5% more instructions than 4.0.1 on `field`, 8.4% on `loop`, 4.7% on `objects`, 4.5% on `funccall` and
0% to 2.7% on the others. The profile is flat (no function above 17%), but one cost was in plain sight: `Environment::Lookup` had
grown from two pointers to two pointers and the declared type, 24 bytes, which the calling convention returns through memory, where
two pointers come back in registers. It now holds the slot and the owner, and the value and the type are read from the slot. That
took 4.6% off `field` and `loop` and 2.2% off `funccall` and `objects`. Against 4.0.1 the cost is now 3.5% on `field` and `loop`,
2.3% on `objects`, 2.2% on `funccall` and 1.4% or less on the rest, with the same stripped binary as 5.0.0.

Tried and **not adopted**, counted the same way: a sorted vector in place of the hash table from a field name to its position (within
0.5% on most programs, 0.9% worse on `objects`); forcing `Environment::resolve` inline (0.2% to 1.5% worse, 4 KB more binary); `-O2`
for `-O3` (6% smaller, and anywhere from 7% fewer to 7% more instructions, depending on the program); `-Os` (34% smaller, but 24% to
49% more instructions); `-ffunction-sections` with `--gc-sections` (no change) and hidden symbol visibility (1% larger). Looking for
dead code by listing every function, type and constant named once in the whole tree found two functions, `utf8::boundaries` and
`ValueMap::getMutable`. Only the first was removed: the second is a public member of a header-only library that other programs
embed, and removing it would save a few lines at the price of possibly breaking a caller we cannot see.

Stability was checked by running about 146,000 programs under AddressSanitizer and UndefinedBehaviorSanitizer with `--timeout 3000`:
71,000 copies of the examples, test cases and documentation examples with token and byte edits, truncations, shuffled lines, deep
nesting and boundary numbers, and 75,000 calls of every built-in and DLC function with extreme arguments, random patterns and random
JSON text. None crashed, none ran past its timeout and none drew a sanitizer report. A pattern that would backtrack for a very long
time, such as `[any]*[any]*[any]*c` over 3,000 characters, is stopped by the match budget and answers in about 10 ms. The threads
test is clean under ThreadSanitizer.

## 66. v5.1.0: `DLC:datetime`, and folders in `DLC:filesystem`

**Dates.** A script that has to print today's date, subtract two dates or read one from a log had nothing but `time_now()`. The new
library takes and gives the same number (seconds since the epoch), so nothing converts between the two libraries, and everything else is
arithmetic on the Gregorian calendar (days from a civil date, and back, by the usual integer algorithm), with no use of the C library for
anything but the machine's own offset.

- **A zone is an offset in minutes, not a name.** Names (`Asia/Seoul`) need the time zone database, which is large, differs between
  platforms and changes several times a year, and a script's answer would then depend on the machine's copy of it. An offset the script
  passes in gives the same answer everywhere. `datetime_offset` is the one function that asks the machine, and it is a separate call so
  that the dependence is visible: `datetime_parts(t, datetime_offset(t))` is the local time and nothing else is.
- **`datetime_make` and `datetime_parse` give `empty` for a date that does not exist or text that does not fit, and `datetime_parts` and
  `datetime_format` raise `E4-025` outside years 1 to 9999.** The first two are asked about data that came from outside (a form, a log),
  where "is this a date?" is the question and an error would force a catch around every call; the other two are given an instant the script
  made itself, where a value out of range is a mistake. The same split as `file_read` (missing file: `empty`) and a path that leaves the
  sandbox (error).
- **One pattern language for both directions, with eight tokens.** `YYYY MM DD HH mm ss SSS Z`, text in `[brackets]`, anything else as itself.
  Left out on purpose: month and weekday names (they are words of a language, and a table for each language is a library of its own),
  the 12-hour clock, a two-digit year (the century is a guess) and a variable width (`D`, `H`), which make parsing ambiguous. `Z` is one
  token, written `Z` for UTC and `+HH:mm` otherwise, which is what ISO 8601 and JSON timestamps use; a pattern that needs `+00:00` is
  not offered. Parsing is strict (fixed widths, nothing left over), and a part the pattern does not mention is 1970, January or the 1st, so
  `datetime_parse("12:30", "HH:mm")` is a time of day.
- **No date arithmetic functions.** Adding seconds and days is `+`. Adding a month has a policy in it (31 January plus a month is 28, 29 or
  3 March), and a script that needs one writes it with `datetime_parts` and `datetime_make`, where the choice is visible.
- **Leap seconds do not exist and the weekday is ISO** (1 is Monday), so that 7 is Sunday and `weekday` can be compared and subtracted without
  a table.

**Folders.** `file_isdir`, `file_list`, `file_makedir`, `file_removedir`, `file_copy` and `file_move` keep to item 30: every path is confined by the
same sandbox check before anything is touched, and an operating system failure is `false` or `empty`, not an error. `file_remove` still
takes regular files only.

- **`file_list` gives names, sorted by bytes.** The order of a directory is up to the file system, so a script's output would differ
  between machines; sorting gives one order everywhere. A name is not a path, and a script that wants the path joins it, which is also
  what `file_isdir` needs to tell a file from a folder.
- **Nothing replaces anything.** `file_copy` and `file_move` stop at an existing destination (the underlying `rename` would silently replace a
  file, so `file_move` looks first). A script that wants to overwrite removes the old file, which says so.
- **`file_removedir` takes an empty folder only, and no function removes a folder with something in it.** A recursive delete in a
  sandbox is one wrong path away from the whole sandbox, and clearing a folder is a short loop over `file_list` that anyone reading the script
  can follow. `file_removedir` exists because a library that can make a folder and cannot unmake it leaves every test and script with
  litter.
- **The allowed folder itself is never moved or removed**, and every path, including both ends of a copy or move and a path through a
  symbolic link, goes through the same sandbox check as before.

## 67. v5.2.0: a bytecode machine in place of the tree walk

Items 21, 24 and 65 each ended at the same place: the evaluator walked the syntax tree, the profile was flat, and what was left
was the cost of walking (a dispatch on the kind of each node, a hash probe for each name, a C++ call for each nested node). 5.2.0
removes that cost by compiling the tree. What the language does is unchanged; [The bytecode machine](bytecode.md) describes the
result, and this item records the decisions.

- **Registers, not a stack.** A stack machine needs a push for each operand and a pop for each result, so `total = total + i` is
  four or five instructions; with registers it is one, because a variable *is* a register and an instruction names its operands.
  The compiler already has to know every variable of a function to give the parser's rule `E2-010` meaning, so giving each a
  register costs nothing more.
- **A fixed sixteen-byte instruction with offsets for operands.** Three 32-bit operands leave room for any frame and any jump
  without a second encoding, and an operand that is already the register's distance in bytes from the frame saves the machine a
  multiplication on every access. Code size is not what limits this engine; a program's code is small beside its tree.
- **Compiled when first needed, piece by piece.** A function is compiled at its first call and a top-level statement just before
  it runs. Compiling a whole program ahead was rejected for three reasons: a statement of the top level can use a variable
  directly only if the compiler knows that the statements before it declared it, and with which type, which is known once they
  have run (a `use` among them can declare anything); a function that is never called should cost nothing; and every mistake that
  the old engine reported when its line ran must still be reported then, so nothing is gained by looking for it earlier. Where
  the compiler can see such a mistake (`stop` outside a loop, an assignment to a constant) it emits an instruction that raises it.
- **A name is settled by the compiler where its answer cannot change, and looked up where it can.** The language lets a variable be
  declared in one branch of an `if` and read after it, be declared twice with two types in two blocks, appear through `with`,
  be linked by `global` halfway down a function, or arrive from a module. Each of these was a property of the old `Environment`,
  and programs and tests depend on them. The compiler therefore tracks which variables are certainly declared at each statement
  and uses a register directly only then; every other use carries the chain of places to try, in the old order, and the machine
  walks it. The meta word of a register (declared, constant, type) exists for those uses and is only kept for the variables that
  have one; the compiler finds out which by compiling the piece again when a use asks, which ordinary code never does.
- **Type checks are left out only when the compiler has a proof.** A store into a `number` variable of the sum of two `number`
  variables cannot fail, and the instruction writes its result into the variable's register. Everything else is checked by the
  machine, with the same error as before. The rule "a variable keeps the type it was declared with" has one implementation less
  to trust than it seems: the proof and the check are both exercised by the build that proves nothing (item 69).
- **A call makes a frame on top of its arguments, and the machine does not call itself.** The arguments are computed into
  consecutive registers and become the callee's parameters where they are; the result comes back in the same register. One loop
  runs every frame. This is what removed the stack a call used (item 68), and it is most of the gain on programs that call.
- **Errors are still C++ exceptions.** They cost nothing until one is thrown, the libraries already throw them, and `or_else`
  needs only a table of which instructions each handler guards. Unwinding without exceptions would have meant an error return
  from every helper and library function. The catch blocks read no local of the loop, so the loop's state stays in machine
  registers; that alone was worth 6% to 10% on the benchmark programs.
- **What did not change.** Values and reference counts, the parser and the tree (compiled code points back into it for the
  position of an error), the library interface, the class model, the order in which everything is evaluated, the step count of
  every program, and the text of every error.

Cost, counted in instructions as in item 65 (`valgrind --tool=callgrind`, release build, against 5.1.0):

| Program | What it does | 5.1.0 | 5.2.0 | Fewer by |
| :--- | :--- | ---: | ---: | ---: |
| `fib` | `fib(30)`, 1.3 million calls | 4,063 M | 832 M | 4.9x |
| `calls` | 1.5 million calls with a default parameter | 3,570 M | 817 M | 4.4x |
| `loops` | 5 million passes of `loop repeat` and `loop while` in a function | 4,903 M | 752 M | 6.5x |
| `toplevel` | The same loops at the top level | 4,903 M | 1,265 M | 3.9x |
| `fields` | 1.5 million field reads, stores and method calls | 4,541 M | 1,146 M | 4.0x |
| `objects` | 800 thousand objects made, with `init` and method calls | 4,666 M | 1,634 M | 2.9x |
| `collections` | Lists, maps and f-strings | 1,737 M | 979 M | 1.8x |
| `text` | Library calls on text and lists | 199 M | 161 M | 1.2x |
| Start-up | `print("hello")` | 2.98 M | 2.76 M | 7% fewer |
| The examples and test cases of 5.1.0, once each | 87 programs | 317 M | 296 M | 7% fewer |

The last two rows are what a short script sees, and the machine is not what makes them lower. Compiling is not free: a
statement of the top level is compiled and then run once, and on such code what the machine saves in running it the
compiler spends. `classes/with_block.cuff` is made almost entirely of such statements; on a build with symbols, 5.1.0 runs
its top level in 74 thousand instructions, and 5.2.0 in 76 thousand to run it and 65 thousand to compile it. Start-up is what
is cheaper. The parser and the interpreter each measure the thread's stack before they begin, glibc finds the first
thread's stack by reading `/proc/self/maps`, and 5.1.0 did that three times for `cuffc hello.cuff`, at about 125,000
instructions each. 5.2.0 keeps the answer for as long as the stack limit is the same ([Resource limits](resource-limits.md)).
That saves about 245,000 instructions on every run, which over the 87 programs is about the 21 million by which they come
out lower: on code that runs once, compiling and the faster machine about cancel out. The key is the stack
limit because glibc and Bionic derive the first thread's stack from it, so `setrlimit` in an embedding program is seen at
the next parse or run; and the answer is not kept with musl, which measures the stack by how far it has grown. Wall-clock
times follow the instruction counts (`fib` 246 ms to 47 ms, `loops` 302 ms to 46 ms on the development machine). A program that spends its time in libraries gains
little, as `text` shows: the library is what it was.

Two more things got cheaper on the way that are not the machine: `%` on two whole numbers takes an integer route that gives the same
value as `fmod`, down to the sign of a zero result, at a seventh of its time (20 million pairs compared bit for bit, the limits
of a double among them); and a whole number is turned into text by writing its digits, where `snprintf` was called before.

What it costs: the stripped `cuffc` is 1,008 KB where it was 881 KB (14.4% larger), and the engine source is 796 KB where it was
613 KB. A compiler and a machine are more code than a tree walk. Memory is the other way round: a program at the call depth
limit peaks at 5.5 MB where it peaked at 7.4 MB, because a frame is a few registers and a call no longer has a scope with a
table of its own.

Tried and **not adopted**:

- *Leaving a frame's registers uncleared when it returns.* It would save a pass over the registers on every return, and a list a
  function built would then stay alive until another call happened to reuse the register. Memory that is held by nobody a
  program can name is a worse property than a slower return.
- *Moving a value by copying its bytes.* It would shorten every move, and it relies on `std::shared_ptr` being movable that way,
  which every standard library allows in practice and none promises.
- *Keeping the program's variables in registers.* A top-level loop reads and writes its variables through one more instruction
  each (`GetG`, `SetG`), which is the difference between `toplevel` and `loops` above. Registers would need the variables written
  back before every call, every `use` and every error; the gain is real and the risk was judged larger. A program that loops for
  long at the top level can put the loop in a function.
- *Remembering the callee in the call instruction.* A function can be declared again by a later entry in the shell, and a class can
  take the place of a function's name, so the cache would need invalidating everywhere a name can change. The table lookup it would
  save is three instructions.
- *A `switch` for the labels.* Built with the same flags it runs 3% to 10% more instructions and takes 5% to 20% longer, for 12 KB
  less binary. It stays as the form for compilers without labels as values, and is tested (item 69).
- *Telling the compiler that its own code is cold.* 4 KB smaller, 0.3% more instructions over the examples and test cases.

Two properties of the loop are easy to lose and are written down in [The bytecode machine](bytecode.md#rules-for-changing-the-machine):
on Linux, GCC gives the whole loop a frame pointer, and so takes a register from it, as soon as one call in it passes a seventh
argument on the stack; and a jump through the label table runs no destructors, which Clang refuses to compile and GCC compiles
into a silent leak.

## 68. v5.2.0: what the stack budget is for

Items 22 and 45 bounded the native stack because a call in a script was a call in C++: each used about 1.3 KiB, more with every
block it was nested in, and the stack budget was what stopped a function with a large body before the call depth limit could.
With item 67 a script's call uses no native stack. Recursion to the call depth limit runs inside a budget of 5 KiB, and on a
thread with a 256 KiB stack (`limits_test.cpp`).

- **The call depth limit is now the only limit on recursion**, and it is reached at the same depth by every function on every
  platform. Before, the depth a program reached before `E4-017` depended on the function's body and on the thread's stack. A
  program that recursed deeply through large functions and failed can now run; none that ran can now fail. The limit itself was
  left where it is: it is part of what the language promises, tests and programs expect it, and raising it is a decision about
  the language, not a consequence of the engine.
- **The stack budget remains, for what still nests inside the engine**: the compiler following nested blocks (about 0.3 KiB a
  level), an object's `to_str` run because a value is shown (1.1 KiB), a field's default value that makes another object
  (1.6 KiB), and a module that loads a module. The first and last are bounded by the nesting limits and the middle two by the
  call depth limit or by the budget: a default value that makes an object of its own class never finishes, and `E4-017` is how
  that ends. `Limits.h` ties the default budget to the call depth through the cost of one nested `to_str`, where it used to tie it
  to the cost of one plain call.
- **The message of `E4-017` for the budget is unchanged** ("native stack budget exhausted — calls and blocks are nested too
  deeply"), because calls made by the engine and nested blocks are still what it means.
- **Item 45 still holds, and was checked again.** The loop of the machine is one large function through which every uncaught
  error unwinds, so on Windows it must not have a frame pointer together with saved `xmm` registers. The MinGW-w64 build was
  disassembled: the loop addresses its frame from `rsp`, and no function of the engine saves `xmm6` to `xmm15` relative to a
  frame pointer. (Windows passes arguments in a way that never produces the pushes which give the Linux build its frame pointer.)
- **The larger stack the Windows build asks for stays**, for the parser: a source nested to the limit still needs it.

## 69. v5.2.0: how a rewrite of the engine was checked, and what it found

A change that is meant to change nothing has the best possible test: the thing it replaces. The old engine was kept as a
binary, and every program was run through both.

- **Every example, test case and error case**, with and without small step budgets (1, 2, 3, 7, 20, 61, 150, 400, 1,000 and
  3,000 steps), so that a budget runs out at the same statement with the same output before it.
- **About 110,000 generated programs.** The generator (now `tests/fuzz.py`) writes what people do not write on purpose: a name
  read after the one branch that declares it, a name declared twice with two types, places through `with` and through fields,
  `global` at random points, a module loaded into a function or a block, `fail` and `or_else` everywhere, constants, wrong
  arguments. Half of them were also run as sessions, split into several entries for one interpreter as the shell would run them,
  which is where a function meets a variable that was declared again with another type after the function was compiled.
- **The same under AddressSanitizer and UndefinedBehaviorSanitizer**, and the suite's threads test under ThreadSanitizer.

Four mistakes in the new engine were found this way and none by the hand-written tests, which is the argument for the method:
an `init` that returns `self` gave back an empty value; assigning to an element of a constant map was allowed; an `init` that
failed left a flag written into an object that had just been freed; and `x = x` for a list or an object released it. Each has a
test now (`classes/init_return_value.cuff`, `errors/collections/constant_map_element_write.cuff`, `values/self_assignment.cuff`; the
third is `errors/classes/class_init_error_no_object.cuff`, which only a sanitizer build can fail).

The comparison also found places where the old engine was wrong, and 5.2.0 does not reproduce them:

- **The type of a `loop each` variable was only checked for a list.** `loop each number key in a_map` ran with `key` holding a
  str, although the language reference says the type is checked for every element. It is `E4-020` now, for a map's keys and a
  text's characters as for a list. This is the one change of 5.2.0 that can stop a program that ran.
- **An error in a function from another file was drawn against the wrong text in four cases**: in a parameter's default value, for
  `stop`, `skip` or `return` outside a loop or function, in a field's default value, and inside a `to_str` that `print` ran. The
  line and column were right and the text beside them came from the file that made the call. The machine stamps an error with
  the text of the code it leaves, so there is one rule and no cases.

For the part of the engine that has no predecessor to compare with, two builds stand in: `-DCUFF_DYNAMIC_NAMES` makes the
compiler prove nothing, so every name and every type goes through the machine's own lookup and check, and `-DCUFF_VM_SWITCH`
replaces the label table. Both must pass the whole suite and agree with the normal build on generated programs; CI runs that
(`sanitizers.yaml`, the `other-routes` job). The first is the more useful: it turns a route that an ordinary program takes for
one name in fifty into the only route there is.

Other platforms. The MinGW-w64 build of `cuffc` and of every unit test was run under Wine and gives the output of the Linux build on
every example and test; Wine looks file names up without regard to case, so it also reproduces the `dlc_filesystem_folders` failure
that Windows and macOS showed, and shows the rewritten test passing. The WebAssembly build was made with Emscripten 3.1.6 (an old
one: `STACK_SIZE` had to be written `TOTAL_STACK`) and run under Node 22 on every example and test. It passes them, with three
exceptions of one kind that is not new: a program whose nesting is inside the engine (a default value that makes its own class,
and a pattern group repeated many times, in `regex_recursion_limit` and `phenomena/regex_run_length`) overflows the JavaScript call
stack before the engine's own limits are reached, because with Emscripten's exception handling every C++ call in a `try` goes
through a JavaScript frame. 5.1.0 fails all three in the same way, and fails two things that 5.2.0 passes: a script's own runaway
recursion, which was nested C++ calls then and is frames of the machine now, and a repeat of one character over a thousand
characters, which nested then and is a scan now (item 70). Not checked, and said so in the changelog: macOS, Windows itself, a browser, and the Emscripten
version the release is built with.

## 70. v5.2.0: what a review of the rest of the engine found

With the machine checked against its predecessor (item 69), the parts around it were looked at with tools of their own: the suite on
a build with checked containers (`-D_GLIBCXX_DEBUG`) and on a Clang build with AddressSanitizer, UndefinedBehaviorSanitizer and the
float checks GCC leaves out (`float-cast-overflow`, `float-divide-by-zero`); every library function and method called hundreds of
times with arguments chosen at the edges (zero and negative zero, 2<sup>53</sup>, infinities, NaN, surrogate code points, empty and
very long text, a list that contains itself); four thousand programs with random bytes inserted, removed or swapped; and the engine
hosted by programs that change what the process looks like (its locale, its open files). The sanitizers and the mutated programs
found nothing. The rest found the following, all present in 5.1.0 as well.

- **The locale of the process reached scripts.** `strtod` and `printf` use the decimal point of the C library's locale, and
  `toupper` its letter case. A host that calls `setlocale(LC_ALL, "")` on a German machine read `1.5` in a script as `1` (so
  `1.5 is 1` was `true`) and printed `0,25`; on a Turkish machine `str_upper("istanbul")` was `iSTANBUL`. Numbers now go through
  `engine/common/NumberText.h`: a number is parsed with `strtod` as before, and only when `strtod` stops at the `.` is the text
  given again with the locale's own point, which `printf` reports; printed numbers have whatever the locale put in place of the
  point replaced by `.`. Both cost nothing where the locale already writes `.`. `strtod_l` and `uselocale` were the
  alternative; they differ on every platform (glibc has no `snprintf_l`, Windows spells them `_strtod_l` and `_create_locale`),
  and `std::from_chars` for floating point is a deleted function in the libc++ that Emscripten 3.1.6 ships, libc++ being also
  the C++ library of macOS. Letter tests and case are ASCII arithmetic (`engine/common/Ascii.h`).
  `tests/unit/locale_test.cpp` runs scripts under such locales where the machine has them; GitHub's Linux runners usually do not,
  its macOS and Windows runners do.
- **A request with more than 1,024 files open ended the process.** The client waited for its socket with `select()`, whose set
  cannot hold a descriptor numbered 1,024 or more; glibc's checking aborts there, and without the check the stack is overwritten.
  A host that serves many connections passes that number easily. The wait is `poll()` on POSIX systems; Windows keeps `select()`,
  whose set holds handles rather than bit positions. The same change made every wait end at the request's deadline: a socket timeout
  set to the whole budget let one read that started late wait the whole budget again, so a 15-second request could take 29.
- **URLs and redirects.** A query right after the host or the port (`http://host?x=1`) was taken as part of it, a fragment was sent
  to the server, an IPv6 host went into `Host` without brackets, and a relative `Location` was resolved against the root of the
  host, so `next` from `/a/b` went to `/next` and `../c` was sent as it was. A `Location` is now resolved by RFC 3986, section 5.2,
  as a browser resolves a link. A chunk size or `Content-Length` that is not a number was read as `0`, which cut the body short
  without a word; it is a malformed response (`E4-028`) now.
- **A repeat of one character could not run past about 1,500 characters.** The matcher keeps its place by nesting (item 10), and a
  repeat nested once for every character it took, so `[any]*` over a 5,000-character text, or `[num]+` over a long run of digits,
  ended in `E3-103`. A repeat whose element is one character test is now matched by a scan: it finds where the run ends and tries
  the rest of the pattern from each shorter end in turn, the order in which the nesting path tries them, so what a pattern matches
  is unchanged. Random patterns run through both versions (800 programs, 160,000 calls) agree everywhere except where 5.1.0
  ran out of its step budget and 5.2.0 did not; there, 5.1.0 given a step budget ten thousand times larger gives what 5.2.0
  gives. Characters taken by a scan count towards the time budget but
  not the step budget, which is for backtracking. A repeated group still nests (`docs/guide/phenomena.md`), and making that
  iterative would mean replacing the matcher, which was not done.
- **Sizes on 32-bit platforms.** `list_join` computed the length of the separators as a product, and an f-string added up its
  pieces before checking the total; on a 32-bit `size_t` (WebAssembly, 32-bit Android) either can wrap round and pass the size
  check. Both now check as they add. `datetime_offset` converted an instant to `time_t` without asking whether it fits, which is
  undefined after 2038 where `time_t` has 32 bits; it gives `0` there, as it does whenever the system cannot say.
- **Smaller things.** `cuffc --ast` printed a number with six significant digits (`Number(1.23457e+06)`); a module was remembered by
  `path::string()`, which throws on Windows for a name outside the ANSI code page; a test added in this release assumed that a
  thread gets exactly the stack it asks for, which arm64 macOS does not do (it adds 12 KiB that the thread's own record shares).

## 71. v6.0.0: tasks in place of the queue

Up to 5.x a call of an `async` function that was not awaited went into a queue that ran after the last line of the program
(item 1). That was asynchronous in name only: nothing could wait, so nothing could overlap, and the value of such a call was lost.
6.0.0 makes such a call a **task**.

- **Cooperative, on one thread.** A task runs until it waits or ends. Threads were not considered: every structure of the
  interpreter would need a lock, a program's behaviour would depend on timing, and the language is meant for beginners. What a
  program waits for is where the time goes (a network answer, a sleep), and cooperative tasks overlap exactly that.
- **A stack of its own.** A task has frames and registers like the program's, kept in the same structure (`Stack`). Switching is
  saving the loaded stack's few pointers and loading another's: the loop returns, leaving the frames in place, and is entered again
  on the other stack. Nothing is copied, so a task that waits deep in a call chain costs only its own frames. A task's first stack
  is small (four frames, 32 registers; about 1.4 KiB), because a program may have thousands of tasks and most are a call or two deep;
  a finished task leaves its stack for the next one.
- **A `Task` value.** The call gives an object of a built-in class `Task`, whose record (`ObjectData::origin`) is the task. A class
  rather than a new type of value: it prints, compares with `is`, fits in a list and an `any` variable, and is checked by `isa`,
  with no new rule. It cannot be made with `Task()` (its `init` is private) or extended (`E4-032`), because a `Task` that no call
  stands behind would be one that never finishes. `done()` is a method of the built-in method table (receiver kind `task`), so a
  user function named `task_done` cannot change what `t.done()` means.
- **`await` of any value.** `await f()` keeps its meaning, a call run in place, so 5.x programs that awaited calls are unchanged.
  `await t` of a task is the new form; which of the two a written `await` is cannot be known before the program runs (`f` may be a
  task-returning function or a variable), so the parser accepts any operand and the machine decides (`Op::Await`).
- **Errors.** A task's error is kept and raised again at each `await` of it, so it is caught where the result is wanted. A task that
  nothing can await (a call written as a statement of its own: the compiler marks it `kCallDiscard`) would lose its error, so that
  error ends the program; so does the error of a task whose `Task` is never awaited, at the end, for the same reason. Errors that end a
  program (a budget) end it from any task. Losing errors silently was the alternative, and is the one thing a beginner cannot debug.
- **What waits.** `await` of an unfinished task, and library functions that hand the machine a `Wait` (`time_sleep`, the network
  requests) through a hook the machine installs for the run. A `Wait` says when it may be over and which socket it waits on, and
  can be advanced; the machine polls every open socket together and sleeps until the earliest moment, so a hundred requests of 50 ms
  each take 0.22 s. Without the hook (a library function called from elsewhere) the same functions block, as they did.
- **The order.** Ready tasks run first in, first out, so a program that never waits prints as it did in 5.x: the tasks run after its
  last line, in the order they were started (`tests/cases/phenomena/async_waits`). One change is deliberate: a module's top level
  no longer runs its tasks at its end; they belong to the program and run when it waits.
- **Waiting inside C++.** A default value, a `to_str` method, a module's top level and a host's `call` run the loop from C++; such a
  task cannot be set aside, because C++ is on the native stack above it. It is *pinned*: the machine runs the other tasks from that
  point until its wait is over. An error that belongs to the pinned task (a deadlock found while it waits) is delivered into the loop
  at the waiting instruction, so an `or_else` around it works, and not thrown past the frames that should see it.
- **Deadlock.** When nothing is ready, nothing sleeps and no socket is open, every task waits for another and none can go on:
  `E4-043`, at the place the program waits. A task that awaits itself is reported at once.
- **Limits.** At most a million tasks that have not finished, ten thousand of them waiting (a waiting task keeps its stack), 32
  requests open at once (the rest wait their turn, so Windows' `select` set is never exceeded). The time limit interrupts a wait.
- **The HTTP client** was rewritten for this as a state machine (`net::Request`: resolve, connect, send, receive) over non-blocking
  sockets with an incremental response reader, so that a request can be advanced a little whenever its socket is ready. The blocking
  `performRequest` is a loop over the same machine, so there is one implementation. The name lookup (`getaddrinfo`) still blocks:
  the portable non-blocking forms differ on every platform, and a lookup is usually answered from a cache.

## 72. v6.0.0: one class for hosts, and what crosses between C++ and a script

5.x had `CuffEngine` (static functions), `Session` (a program in pieces) and `parseProgram`, and a host could only hand text over and
read a report back. 6.0.0 has one class, `Engine`, and four ways across: `run` (text in), `call` (a function of the program, with
values), `get` and `set` (its top-level variables), and `addFunction` (a function of the host, called by name). Values cross as
`cuff::Value`, the engine's own, so there is no conversion layer and a list a host takes is the program's list.

A stack-based API like Lua's was considered and rejected: it suits C, where a value cannot be held, and it makes a host count stack
slots. In C++ a value can be held and copied safely, so the host gets the value. A host function receives `Args`, whose readers raise
the errors a library function raises, so a wrong call to a host function reads like a wrong call to a built-in; `Args::fail` and a
`std::exception` become `E4-042`, which a script can catch, because a device that is not connected is the kind of thing a program
should be able to handle. The engine refuses to be re-entered from a host function (`E4-016`): the interpreter's state is that of
the run in progress. Embedding from other languages was left out on purpose; a C++ host can offer that itself.

`Session`, `CuffEngine` and their result types remain as names for `Engine` and `Engine::Outcome`, so 5.x hosts compile.

## 73. v6.0.0: the grammar review

The grammar was read production by production against the parser and the tests. What was changed:

- **Exponents in number literals** (`1e6`, `2.5E-3`). A number of 10<sup>15</sup> or more already printed in exponent form, which
  could not be written back as source.
- **A letter touching a number** is `E1-003` with the reason: `2x`, `1e`, `0x10`, `1_000`. Before, `2x` was a number and a name, and
  the parser's message did not say why; `0x10` was `0` and `x10`.
- **Empty bodies on one line** for every block (`func later() do: end`). Only a class allowed it, so the rule had an exception that
  nothing explained.
- **Two functions of one name in one file** are `E2-010`. The second one silently replaced the first, also above it, which is never
  what was meant (item 64 made the same choice for variables). A later text may still declare a function again: that is how a shell
  entry corrects a function.
- **`length`, `contains` and `index_of` are built in.** They needed `use DLC:string`, `list` or `map`, and the error for forgetting
  that was the most common one beginners met; the three are about values of the core language.
- **The hint for a reserved word used as a name** covers every keyword in a declaration (`number if = 1`), not only a few.

What was considered and left as it is, as proposals: a word form `not x` of `!` (`not` is reserved already); a trailing comma in the
arguments of a call and the parameters of a function, which list and map literals allow; reporting mistakes the compiler can see
(`stop` outside a loop, a nested `func`, a constant named in small letters, `return value` at the top level) before the program runs
instead of when their line is reached; single-quoted f-strings; and the built-ins `list_insert`, an `exit`, and fixed-decimal number
formatting.

## 74. v6.0.0: memory

- **Cycles are freed.** Values are counted, which frees most memory at once and in order, and cannot free a cycle. A tracing
  collector would need to know every place a value can be held from: the program's variables, the registers of every stack, every
  task, the module tables, and the host, which may hold values the engine cannot see. Instead each engine keeps a record of the
  lists, maps and objects made while it runs (six bytes in each, which fit in the padding a list and an object already had, and a
  slot in a table), and looks for cycles by counting: for each recorded container, the references to it that come from other
  recorded containers. One whose reference count is higher than that is held from outside, by something the engine need not know
  about. Those, and all that can be reached from them, are kept; the rest are held only by each other, and are emptied, after which
  the counts fall to zero as usual. A reference the engine cannot see counts as one from outside, so the search can only fail to
  free, never free too much; that is what lets it run in the middle of a program, at any step. It runs when the step counter says
  so: when enough containers have been made (ten thousand at first, then up to four times as many as are alive while it finds
  little), the counter is lent a value of one, and the next step, which checks the counter anyway, collects; the loop itself has no
  new instruction. A build with `CUFF_CYCLE_STRESS` collects at nearly every step, and the whole suite runs on it under
  AddressSanitizer with leak detection on. A program that makes 200,000 pairs of objects that hold each other ran in 98.7 MB in
  5.2.0 and runs in 9.0 MB; the bookkeeping costs 2.4% on a benchmark that makes a list in every call, and nothing measurable
  elsewhere. A task's result is looked through as a field of its `Task` (only of the object made with the task, never of a copy,
  which would count one reference twice), so a cycle through a task is freed too: an object that keeps the `Task` whose result is
  that object.
- **Smaller values.** A map kept its keys twice (an ordered list and a hash table of strings); it keeps them once, beside a table of
  four-byte positions, and a map of eight keys or fewer has no table at all. 200,000 entries take 23.5 MB instead of 34.5. A
  string's record shrank from 64 to 48 bytes by keeping its cached positions in 32 bits (every string the language can make fits),
  so 300,000 short strings take 38.6 MB instead of 43.1. The kinds of value that need no counting come first in `ValueType`, so the
  test that a value needs none is one comparison, which most instructions make.
- **Running out of memory.** A deeply nested value is taken apart without recursion, as before, but now without a work list either:
  the way back up is kept in the slot the child was taken from, as in a pointer-reversing tree walk, so destroying a value can never
  need memory. The report of `E6-003` is written from 32 KiB the engine set aside for it, and the engine can be used again; a
  failure to find an `or_else` (no memory for the `Error` value it hands over) now unwinds the frames it leaves, which it did not
  (a later use of them read a stack that had gone). Every allocation of each test program was made to fail in turn, 30,000 runs in
  all: none ends the process, except where GCC's library for reading folders does it itself (`std::filesystem::directory_iterator`
  calls `std::terminate` from a function declared `noexcept` when it cannot allocate), which `file_list` cannot avoid.

## 75. v6.0.0: the source in fewer files

The engine was 77 headers, many of a few dozen lines that were only ever included together (eight tokenizer scanners, a header per
statement parser, `ProgramError.h`, `Session.h`, `ParseProgram.h`). It is 44: one per stage where a stage is one idea (`Tokenizer.h`,
`Lexer.h`, `Parser.h`), and the text helpers in `Text.h`. The libraries stay one header each, because a library is what someone
adding one copies. The merge changed no instruction: the binary and the instruction counts of every benchmark were the same as
before it.

## 76. v6.0.0: what the performance checks found

After the tasks were added, a call cost about 4% more instructions than in 5.2.0. The instruction loop had lost a register: the
function that starts a task took seven arguments, the seventh went on the stack, and GCC then kept a frame pointer for the whole
loop, the largest function of the engine. With six arguments (the location is read where it is needed), and the code that runs
only when a task waits kept out of line, the loop has its registers back.

The libraries of item 77 and the changes of item 78 changed nothing that the loop runs, and still cost calls 3% more instructions:
with more code around it, GCC inlined `make_shared<ValueMap>` into the loop, where it had called it, and the register allocator then
kept `fr` on the stack, so `fr->ip = ++ip` loaded it at every instruction. Making a map is now a function of its own, out of the
loop. Which arrangement was best was measured (a map made out of the loop, a list too, both, neither), not reasoned out; the rules
for changing the machine now say to count instructions after any change to what the loop inlines. The benchmarks now run in 0.3%
(making objects) to 9.2% (lists, maps and f-strings) fewer instructions than in 5.2.0, calls 2.4% fewer, apart from a 2.0% longer
start (the larger prelude and the record of values) and the 5.6% of a function that makes a list in every call (item 74). A build
from before the libraries counted calls 5.1% fewer; that arrangement of the loop was not found again.

## 77. v6.0.0: more libraries

- **`DLC:csv`** follows RFC 4180 and reads what spreadsheets write: quotes, quotes written twice, line breaks inside quotes, CRLF,
  LF or CR, a byte order mark. Every field is a `str`, because a reader that guesses types turns `007` into `7` and `1e3` into a
  thousand, and the program cannot tell; `to_number` is one call away. A row of records with too many or too few fields is an error
  with its number rather than a map with missing or extra keys, since a ragged file is almost always a broken one. A blank line is
  no row, so a file that ends in one line feed or two reads the same.
- **`DLC:hash`** is written without a dependency, as the engine is: SHA-1, SHA-256, SHA-512 and MD5 straight from FIPS 180-4 and
  RFC 1321, HMAC from RFC 2104, PBKDF2 from RFC 8018, CRC-32 from a table. They are checked against the published vectors in
  `tests/cases/libraries/dlc_hash`, and were compared with Python's `hashlib`, `hmac`, `base64` and `zlib` on every length from 0
  to 139 bytes (all the block boundaries) and a few larger ones, 592 results in all, with no difference. Every function takes bytes,
  as a `str` or a list of numbers, because that is what a hash is defined on and what `file_read` gives; a hash is returned as
  hexadecimal text, which prints, compares and stores as an ordinary string. A random source for salts was left out: `DLC:random`
  is not one, and the operating systems' sources differ (and `std::random_device` is not one everywhere). `hash_equal` exists
  because `is` stops at the first difference.
- **`DLC:path`** is text only and knows one separator, `/`, so that a program gets the same answer on every machine; that is also
  what `use` and `DLC:filesystem` take. It was compared with Python's `posixpath` (`normpath`, `basename`, `dirname`, `splitext`)
  on 255 paths, including the edge cases of dots and slashes, and agrees on every one.
- **`DLC:bytecode`** was written too, to show what the compiler made of a function as `cuffc --bytecode` does, and taken out
  before the release: it was for learning the machine rather than for programs, it needed a door from a library into the
  interpreter that nothing else needs, and `cuffc --bytecode` already shows the same thing.

## 78. v6.0.0: the texts of one engine are one program, and `DLC:hardware`

- **A later text cannot declare again what an earlier one declared.** An engine runs its texts (the entries of `cuffsh`, the pieces a
  host gives `run`) against one interpreter, so they are one program written a piece at a time. Up to now the engine let a later
  text declare a function, a class or a top-level variable again and replaced the earlier one: that was there for the shell, so
  that typing a function again would correct it (items 59 and 64). The shell is a tool on top of the engine, and the engine should
  not carry a rule for it; and in a program, two declarations of one name are never both meant, which is why one file already
  rejects them. So the rule is the file's rule everywhere: the parser of a later text is given the names that the earlier texts
  declared at their top level and that the program still has (a variable counts only once its declaration has run, so a text that
  failed before that line does not take the name), and declaring one of them again is `E2-010`; a class is `E4-038`, as in one
  file. The shell has no rule of its own and runs what it is given; to change a function, a session starts again with `:reset`.
  This replaces the part of item 59 that lets a class be declared again in a session, and the part of item 64 that lets a shell
  entry declare a name again. With nothing replaced, the registry no longer needs to know which run declared a class.
- **A text's declarations are made all together or not at all.** A text's functions are registered before its classes, and a class
  can still fail (a parent that does not exist, an inheritance cycle). Before, the functions stayed; under the new rule that would
  leave a name taken by a text that never ran, so correcting the class and running the text again would fail on the functions.
  Now a failure takes back what that text registered.
- **`DLC:hardware`** gives a program the parts of its device: battery, buttons, lights, a buzzer, a screen, a serial line, sensors,
  digital and analog pins and PWM. They were chosen for being on many devices (a laptop's battery, a washing machine's buttons,
  buzzer and display), or for being on fewer but being of real use (pins, PWM, an analog input). The engine reaches none of them
  itself: the host gives each part as a function in `Options::hardware`, the same way it gives functions with `addFunction`, so
  the engine stays without a dependency and the part means what that device makes it mean. A part the host does not give is
  `E4-044`, a new code, so that a script can tell "this device has no battery" from a failure of the battery (`E4-042`); there is
  no separate switch, because a part that is not given is off. `hw_supports` exists so that one program can run on a device with
  the part and on one without, without catching errors for it. Arguments are checked before the host is called, and what comes
  back is checked too, so a host's function sees only values in range and a script never sees a battery at 120%. Every number
  that names a part is the host's own, from 0 to 65535: the engine cannot know what pin 13 is wired to, and does not try. A pin and
  a serial line take one name each, read with fewer arguments and written with more, as the list of parts was agreed with one
  name for each; a part that works one way only says so in its `E4-044`. `cuffc --hardware` gives what a desktop computer has without
  a library (the battery and the temperature on Linux from `/sys`, the battery on Windows, a beep), and nothing else: a computer's
  pins and serial ports are not for a script to pick by number.

## 79. v6.1.0: bit operations in `DLC:math`

- **They are functions, not operators.** `&`, `|`, `^`, `<<` and `>>` would be new grammar, and `^` reads as a power to many
  people; as functions they cost nothing to the parser and the loop, and sit with the other number functions in `DLC:math`.
- **The numbers are the whole numbers a `number` holds exactly, 0 to 2^53 - 1.** A wider range would round the bits away. There
  are no negative numbers, because a number has no width: `-1` is not "all ones" until one says how many. So `math_bit_not` takes
  the width, and a negative argument is `E4-025` instead of a two's complement of a width the program did not choose.
- **Nothing is lost silently.** A shift left that would push a bit past the 53rd is `E4-025`, as a result too large is for
  `math_pow`; a program that wants the low bits of a wider value takes them first with `math_bit_and`.
- **`math_to_base` and `math_from_base`** come with them because the language has no hexadecimal or binary literals (`0x10` is
  `E1-003`), and bits are read and written as such digits. `math_from_base` takes only digits, like `to_number`
  takes only decimal text: no sign, no `0x`, no spaces.
- **They are registered from one table of function pointers**, as `DLC:hardware` is, so the nine of them add one copy of the
  `std::function` machinery instead of nine: `cuffc` grew by 8.5 KB, where lambdas made it 16.7 KB.

## 80. v6.2.0: builds without some libraries, paths as UTF-8 on Windows, and faster text

- **A library left out is a library that does not exist.** `-DCUFF_EXCLUDE_DLC_<NAME>` (`make EXCLUDE_DLC="..."`) removes the
  library's row from `dlcTable()`, and everything that knows a library by name follows from that table: `use DLC:<name>` is
  `E5-004` with the hint listing what is there, the library's methods are not methods ("has no method"), and the flags that only it
  reads are unknown options and are not in `--help`. There is no second kind of error for "not in this build": a program cannot
  tell such a binary from one of a language that never had the library, which is the point, and which keeps the error codes as
  they are. The two hints of the engine that named a library's function (`str_upper`, `DLC:math`'s rounding) give their advice
  without it in a build that lacks the library.
- **Nothing is compiled differently, only not referred to.** The headers are still included, so the types a host fills in
  `Engine::Options` (`Hardware`, the network and file system options) exist in every build and a host compiles against either;
  a field of a library that is not there is not read. With no row, nothing calls the library's registration, and the linker keeps
  none of its code. The one exception is the socket client, which `CUFF_EXCLUDE_DLC_NETWORK` also leaves out as
  `CUFF_DISABLE_NETWORK` does, so that its platform headers are not needed either. `CUFF_DISABLE_NETWORK` itself keeps its meaning:
  the library loads and its functions say that the feature is unavailable.
- **`DLC:convert` cannot be left out** (`#error`): its functions are built-ins of every program, and leaving out only the name
  would make a library that is absent and present at once.
- **The documentation describes the full build.** A library that one binary leaves out is still part of the language; the pages,
  the IDE's word lists and the function index stay as they are. What each library costs is in the build documentation, measured.
- **Every build file checks the names against one list**, `engine/dlc/libraries.txt`, because a misspelt name would otherwise
  leave the library in without a word. Its one line is make syntax (`DLC_NAMES = math string ...`), so the three makefiles
  include it, and CMake, the shell and batch scripts and CI read that line; there is no copy to keep in step. `tools/docs.py
  check` keeps it equal to the table, fails when a build file has a list of its own, and keeps the three makefiles'
  `dlc_upper` the same: one with a parenthesis missing fails only when a name is given, which an ordinary build never does. `tests/run.sh` with
  `EXCLUDED_DLC` runs the suite on such a binary: a test that stops at the library that is not there counts as left out, every
  other test must pass as it does in the full build, and a binary that still has the library fails at once.
- **Paths that a host hands in are UTF-8, on Windows too.** Up to 6.0.0 the engine read `scriptDir` and `rootDir` in the ANSI code
  page on Windows, as `std::filesystem::path(std::string)` does there. A name outside that code page could not be passed at all, and
  the shell, which had the name in UTF-8, converted it with `path::string()`, which throws for such a name; its fallback then gave
  the engine "." as the script's folder, so a module beside a script in a Korean-named folder was not found on a Windows set to
  another language. `hostPath()` reads the string as UTF-8, and reads it in the ANSI code page only when it is not valid UTF-8,
  which in practice is every ANSI path with a non-ASCII character; a host that passed ANSI paths keeps working. `cuffc` reads its command
  line as UTF-16 and a script file through the wide API, as `cuffsh` already did, and while it runs on a console it writes UTF-8
  and reads the keyboard through `ReadConsoleW`, so `print("한글")` and `input()` work on a Korean console without `chcp 65001`.
  The console's code page is put back when it ends, also on Ctrl+C.
- **An f-string writes a number, a boolean and `empty` itself.** Each expression of an f-string used to become a `str` (`ToStr`)
  before `Concat` joined them, which for a number is an allocation and a release for text that is copied once more at once.
  `ToStr` now leaves those three as they are (they come before `Str` in `ValueType`, so the test is one compare), and `Concat`
  writes their text into the result. A list, a map or an object is still made a `str` by `ToStr`, because showing an object can
  run its `to_str`, which runs bytecode; `Concat` itself never runs any.
- **A number's text is written without `floor` and two digits at a time.** `cuffNumberText` tells a whole number by the round
  trip through `long long` (a whole number below 10^15 fits) instead of calling `floor`, which on the x86-64 baseline is a call
  into the C library, and writes the digits in pairs from a table. It gives the same text as before: 6.2 million numbers (every
  whole number to 100,000, the powers of ten around their edges, random whole numbers below 10^15, random doubles of every
  magnitude) were compared with the 6.0.0 code, and none differed. `print` puts its line together and writes it once, where it
  wrote each piece and each space to the stream; a `str` over 4 KB is written as it is, and when showing an object fails, what came
  before it is written first, as it was.
- **`t = t + more` adds in place when `t` alone holds the text.** A `str` never changes once made, so a loop that adds to one copied
  it whole on every pass: 20,000 pieces cost 2,077 million instructions, nearly all of them `memcpy`. When the `Add` writes into the
  register it reads (`Add r0 r0 r1`, which is what the compiler makes of `t = t + more` for a local `t`) and the text's count of
  holders is one, `binarySlow` appends to it. No one else can see the change: a second variable, an element of a list or map, a
  parameter that was passed the text, or a constant of the program each holds a count, and then a new text is made as before. The
  same 20,000 pieces now cost 26 million. An assignment to a constant is a `Raise` that runs before any `Add`, so a constant is
  never added to. The text objects are made as `StrData`, not `const StrData`, so that changing one that a single value holds is
  not a change to a `const` object; what a text remembers about itself (ASCII or not, its length in characters, where the last
  index was) is kept when an ASCII text gets ASCII added, and forgotten otherwise, because a byte that ended no character can
  end one once more bytes follow it. `t = t + a + b` still copies, because its first `+` makes a text of its own; changing the
  compiler to write it into `t` would leave `t` changed when the second `+` fails, which a program that catches the error could
  see.
- **Measured** in instructions (callgrind) against 6.1.0: 1.43x fewer on a program that only builds
  f-strings, 1.36x on one that prints 100,000 lines of numbers, 1.27x on the text benchmark, 1.99x on the collections benchmark
  (whose string loop was the quadratic case), 80x on building a string of 20,000 pieces, and within 0.01% on `fib24`, `calls`,
  `objects` and `fields`.

## 81. v6.2.0: backtraces

- **Recorded on the way out, not kept on the way in.** Nothing is written while a call is made: the frames are already on the
  machine's stack, and `handleError`, which leaves them one by one when an error unwinds, adds each to the error
  (`CuffError::trace`) before it goes. So a program that does not fail pays nothing; a caught error pays for the frames it left.
- **Each entry is where the error is in that frame.** The innermost is where it was raised; every other one is the call the
  error came out of, which `noteCaller` takes from the caller's instruction (a call, or the `ToStr` of an f-string that showed an
  object) before the frame is left. It does not use `Frame::callLoc`: a call the engine makes itself (an object's `to_str`) records the
  function's own declaration there, which is not where it was called from. A frame whose error points into its caller's text
  (`noStamp`: a wrong argument) adds nothing, because the caller's entry is that place. A task's first frame has no caller in its
  stack; when its error reaches the frame that awaits it, that frame's entry is its `await`.
- **Bounded.** A run of the same entry (a function calling itself from one place) is one entry with a count, so the call depth
  limit's thousand frames are one line. After 30 distinct entries only the last 10 are kept, in a ring, with the number left out:
  a report shows where the error is and where the program entered, and an error costs at most 40 entries.
- **An error raised again keeps its first frames.** `fail err` of a caught error that is unchanged throws the original
  `CuffError` again; its backtrace goes on, and the frame of the `fail` is added at the `fail`. An `Error` the
  program made and raises for the first time starts its own.
- **In the program: `Error.backtrace`.** The handler's `Error` gets a list of maps, `function`, `file`, `line`, `column` and `repeated`,
  innermost first, the same entries as the report. Maps rather than text so that a program (or the IDE) can read them, and a field
  like the others rather than a method so that it is there in `print(err.backtrace)` and survives `copy()`. The field is new on a
  built-in class, so a program whose own `Error` subclass declares `backtrace` is `E4-037` now: the name was chosen to make that rare.
- **In the report: under the snippet, before the hint,** and only when a call led to the error, so the report of an error at the
  top level is what it was. Each line has the text of its source line, cut at 60 characters, because a line number alone means
  little in a file one is not looking at.
- **Cost.** Building the `backtrace` value is a list and a map per entry, made when a handler that names the error catches it: a
  loop that does nothing but catch 40,000 errors in a function runs 13% more instructions (an error was already about 38,000
  instructions to raise, catch and describe); the benchmarks that do not fail are unchanged.

## 82. v6.3.0: fixes, speed and portability

- **`t = t + more` in place for a global and a field too.** 6.2.0 added to a text in place only when the variable was its one
  holder, which is a local: a top-level variable or a field is read into a register first, so the text has two holders, and
  the `+` still copied it. Most beginners' programs build text at the top level. The `+` now looks at the instruction after it:
  when that writes the result back into the global (`SetG`, `SetGU`) or into a field on `SetField`'s fast path, and that
  place holds the same text, the place and the register are its only two holders and the place is about to be overwritten
  with the result, so the text is added to where it is. A field is added to only where its write cannot fail (not constant,
  not private to another class, of a type that `str` fits), because a write that then failed would leave the field changed.
  Building a string of 20,000 pieces at the top level runs 36 times fewer instructions, in a method's field 21 times.
- **A map's table keeps each key's hash.** A map of more than 8 keys finds them through a table; each new key was hashed for
  the search, again for its place, and once more every time the table grew. The table now keeps a 32-bit hash per key (4
  bytes a key, only once the map has a table), so a key is hashed once, the table is rebuilt from the kept hashes, and a
  search compares the hash before the text. Storing 50,000 keys and adding 100,000 items runs 11% fewer instructions. A
  map of 8 keys or fewer is as it was.
- **C++20 and C++23.** The engine is C++17, but a host that includes it may be built with a later standard, where the engine did
  not compile: `u8path` is deprecated and `path::u8string()` is a `std::u8string`, so `pathOfUtf8` and `utf8OfPath` turn
  UTF-8 text into a path and back the same way under every standard. Under C++20 the destructors of `unique_ptr` and
  `vector` are `constexpr`, and Clang instantiates them where an inline constructor is defined; the constructors of the
  syntax-tree nodes that own an `Expr` are therefore defined after `Expr` is complete. CI compiles `cuffc` and the embedding
  example as C++20 and C++23 with GCC and Clang.
- **An HTTP status is three digits.** It was read with `atoi`, so `abc` was status 0 and a number too long for an `int` was
  undefined behaviour; a status line whose code is not three digits is now "malformed status line from server".
- **Size.** `cuffc` has the same size as 6.2.0 (its code is 2.4 KB larger, inside the same pages).

## 83. v6.4.0: four built-ins, and speed where programs spend it

- **`args`, `exit`, `assert`, `print_error`.** The built-ins are what a program needs without `use`, and a script run from a
  command line needed four more: its arguments, a way to end with a status, a check that fails loudly, and a line on
  standard error. None of them belongs to a library: they are about the program, not about a kind of value. A function of the
  program with the same name still wins (it always did), so no program that worked stops working.
- **`exit` is not an error.** It throws `ProgramExit`, which is no `CuffError`, so no `or_else` sees it and no report is made;
  the frames and tasks are let go as for an error that no handler may catch. `Engine::Outcome` says `exited` and gives the
  status, and `success` stays true: what the status means is the host's to decide. A status is a whole number from 0 to 255,
  what every operating system can pass on.
- **Arguments belong to the script.** `cuffc` took one script and refused a second; now everything after the script is its
  own, even what looks like an option, as `python` and `node` do. Options for `cuffc` itself come before the script. The engine
  takes them as `EngineOptions::arguments` and copies them into a new list at each `args()`, so a program that changes the
  list changes nothing else.
- **`assert` is `E7-002`**, a program error that `or_else` catches like `fail`. Its condition is truthy as an `if`'s is.
- **Patterns skip where no match can begin.** A pattern is compiled into a tree that the matcher walks with backtracking, and
  `find`, `count`, `split` and the rest tried it at every character. Each character test now also holds a table of the 256
  bytes it accepts (exactly, and with case ignored), worked out once when the pattern is compiled, and the pattern as a whole
  the bytes a match can begin with. A pattern that always takes at least one character is tried only where the text has one of those bytes;
  every other place, the attempt would have failed at its first character, so nothing a program sees changes. Splitting,
  counting and replacing in a short line run 2.4 times fewer instructions. 5,000 generated patterns and texts give the same
  results as 6.3.0, flags and errors included.
- **A library call costs less.** The checks every library function makes of its arguments were inlined into each function
  with the message built in the same place; the message is now built in a function of its own that is only called when the
  check fails, and the check is a compare and a branch. The machine finds a library function by its name's number without a
  call, and hands its result over without the general move. A loop that calls `length` twice a pass runs 25% fewer
  instructions (with the plain pointers below). The checks stay out of line, so the binary does not grow by inlining them into some 300 functions.
- **A library function is a pointer when it can be.** `NativeFn` was a `std::function`, and each of the some 300 library
  functions, a lambda that captures nothing, brought its own manager and invoker with it. `NativeFn` now keeps such a
  function as a plain pointer and keeps a `std::function` only for one that holds state (the interpreter's `task_done` and
  `args`, a host's function). A call goes straight to the function, and `cuffc` is 21 KB of code smaller: smaller than 6.3.0
  even with the four new built-ins.
- **A map key that is a `str` value remembers its hash.** A text's hash is kept beside it once it has been worked out (8 bytes
  more for each text; glibc gives the allocation the same size as before), and appending to the text forgets it. A map looked up with the
  same text again and again, such as a literal key in a loop, hashes it once: 1,000 keys looked up 100 times run 35% fewer
  instructions.
- **Smaller things.** `loop each` takes each item out of its snapshot without the general assignment (28% on a loop that only
  adds); `str_upper` and `str_lower` change an ASCII text in place in a copy; `from_json` and `to_json` copy runs of plain
  characters at once and read a whole number of up to 15 digits without the general reader.
- **WebAssembly stops before the JavaScript stack does.** A repeated group in a pattern, an object's `to_str` that shows
  another object, and a field default that makes an object of its own class nest inside the engine. Natively the engine
  measures its stack; in WebAssembly it runs on the JavaScript engine's stack, which it cannot see, and these ended in a
  `RangeError` thrown out of `cuffRun`. The WebAssembly build now counts: a pattern attempt may nest 240 deep (3,000
  natively) and the machine may run inside itself 100 times, then `E3-103` and `E4-017` as natively. Under Node 22 the
  thresholds at which the `RangeError` came were above 350 and between 160 and 250.

## 84. Errors reported at the part that is wrong

- **An argument, not the call.** An error about one argument (`add_num(): parameter 'n2' expects number`, `hw_led() expects
  argument 2 to be a boolean`) was drawn under the name of what was called. `CuffError::argument` now says which argument it is
  about, counting from 1; `TypeError` and `ValueError` take it as a constructor argument, which the checks of the libraries and
  `Args` pass. `Interpreter::handleError` looks at the instruction the error came out of and, when it is the call and the error
  is still at the call's own location (not one from deeper inside), moves it to where that argument begins. A library function
  reached as a method counts the value before the dot as its argument 1; the program's own methods, the only ones that report
  `ParameterTypeMismatch`, count from the brackets.
- **Where an expression begins.** An expression's location is its operator or name (`a + b` is at the `+`), which is right for
  an error about the operation and wrong for one about the value. `startOf` (`parser/ASTNodes.h`) walks down the left of a
  binary operation, an index, a member and `isa` to where the text of the expression starts.
- **An index or a slice, at the value in the brackets.** An index out of range, a fraction, a missing key and a bound of the
  wrong type are drawn under the index or the bound, and `cannot index into a number value` stays at the `[`. The machine's own
  index, slice and store instructions pass nothing more for it, since adding an argument to those calls changed how the main
  loop was compiled: the error is tagged with which bracketed value it is about and moved by `handleError`, as an argument is.
  A place (`a[i].b = x`) and `remove at` pass the expression, which costs nothing on the way that does not fail.
- **The value or the name a statement is about.** `with 5`, `fail 42`, a `loop repeat` bound and `remove "x" from items` are
  drawn under the value; a class's, a function's and a field's name errors (lower case, declared twice, a constant not in capitals)
  under the name rather than `class`, `func` or `constant` (`nameLoc` on the declarations); `isa Ghost` under `Ghost`.
- **Inside a pattern literal.** The pattern parser records where in the pattern each problem is (`RegexSyntaxError::patternAt`):
  the `(` that is never closed, the backslash of `\d`, the space before a `:`, the start of a count that is too large. A pattern
  written as `p"..."` is moved there when the program is parsed, counting `\"` in the program as the one quote it stands for. A
  pattern made at run time by `pattern(text)` stays at the call: its text is not in the program.
- **A combining character.** The marks for a character that takes no column of its own (a combining accent) start under the
  letter it is drawn on, and the marks of a token count it as no column.
- **`what()` moves too.** `CuffError::relocate` renders the headline again, so a host reading `what()` sees the same line and
  column as the report.
- **Smaller, not larger.** Every node type of the expression tree had its own copy of the table that finds a node's location
  (a lambda inside a template constructor is a new type for each instantiation, and each brought 20 pointers and their
  relocations). `Expr::location()` is the one copy, and `cuffc` is 28 KB smaller than before this change.

## 85. v6.5.0: what a review for safety and speed found

- **Text is hashed with a key.** A map, `list_unique` and the CSV library find text through a hash table, and the hash was
  `std::hash`, which is the same function in every run: a script, a JSON document or a CSV file could carry thousands of keys
  that collide, and each lookup then walked all of them. `texthash::of` (`common/Text.h`) is SipHash-1-3 keyed with 128 bits
  drawn once per process from `std::random_device`, mixed with the clock and an address so that a `random_device` that is
  deterministic (some MinGW builds) or that throws still gives a key that changes from run to run. SipHash-1-3 rather than 2-4:
  the threat is flooding a table, not forging a MAC, and 1-3 is what Rust's `HashMap` uses for the same purpose; it costs no
  more than `std::hash` on short keys, and a `str` keeps its hash once it is worked out (section 83). Nothing a program sees
  depends on the key: a map is ordered by insertion and `list_unique` by first appearance.
- **Removing from a map leaves a gap.** `remove` shifted every later key and value down and re-indexed them, so emptying a map
  of 60,000 keys from the front took 20 seconds. It now marks the slot as gone (`kGone`, so a probe passes over it), empties the
  entry in place and records its position. The gaps are closed in one pass (`compact()`) when they reach half the entries, when a
  new key would fill the table past three quarters, and before anything reads the entries in order (`keys()`, `values()`,
  `index()`, a copy). Those are `const`, so the arrays are `mutable`; that is safe under the engine's contract that a value
  belongs to one thread. Equality compacts first, so that the pointers it takes into one map are not moved by a lookup in the
  other. The 60,000 removals take 0.03 seconds, and looking keys up is as fast as before.
- **`list_unique` and duplicate CSV headers in linear time.** Both compared every value with every earlier one. `list_unique`
  keeps a set per type (numbers, text, the two booleans, `empty`) and compares only lists, maps and objects one by one, which
  `strictEquals` defines and no hash would; a string and 40,000 numbers went from 4 seconds to 0.01. The CSV header check sorts the
  positions by name, so the first repeated name is still the one reported.
- **`hash_pbkdf2_sha256` counts the work it does.** The limit capped the iterations, but every 32 bytes of the key run them
  again, so a 1 KiB key with ten million iterations ran 320 million rounds — minutes, with no time limit looked at. The limit is
  now on iterations times blocks. Each round also allocated two strings and padded byte by byte; after the first round the
  message is always one digest after a key block, so the padding is fixed and a round is two calls of `block()`, about as fast
  as OpenSSL.
- **A request is only what the library writes.** A URL went into the request line as it was written, so a line break in it
  (`"http://host/a\r\nX: 1"`) added a header or a second request, and so did one in a content type. `parseUrl` refuses a space
  and every control character, `network_post` refuses a content type with a line break or a control character, and a redirect's
  `Location` has those bytes percent-encoded, as browsers do, rather than being refused, since servers send such addresses.
  Refusing a URL rather than encoding it keeps what a script writes and what is sent the same thing.
- **Every address that is not public.** The SSRF check covered loopback, the private ranges and link-local. It also refuses
  shared (`100.64/10`), `192.0.0/24`, benchmarking (`198.18/15`), multicast and the reserved addresses above them, IPv6
  multicast and site-local, and judges an IPv4 address carried inside IPv6 by that address: `::a.b.c.d`, `::ffff:a.b.c.d`,
  NAT64 (`64:ff9b::/96`) and 6to4 (`2002::/16`), each of which some systems route to the IPv4 address itself.
- **A link to nothing.** `weakly_canonical` follows every link that leads somewhere, so a path inside the root that ends at a
  link whose target does not exist came back as the link itself, inside the root, and `file_write` then created the target
  wherever it was. Such a path is refused. A link in the middle of a path whose target does not exist cannot be written
  through, since its folder does not exist, so only the last part is checked.
- **`input()` reads a piece at a time.** `std::getline` held a whole line before the string limit was looked at, so a large
  file with no line breaks piped into a script was read into memory whole. It reads 4 KiB at a time and checks the limit after
  each.
- **A lone surrogate in JSON.** `from_json` wrote `\ud800` without its pair as the three bytes of the surrogate itself, which
  is not UTF-8, and every function that walks characters then had to cope with it. It reads as U+FFFD, as Go's `encoding/json`
  reads it and JavaScript's `TextEncoder` writes it.
- **`index_of` on text** counted characters by copying the text before the match; it counts them in place.
- **`tools/docs.py` on Windows** linked the engine without `ws2_32` and `shell32`, so `check` and `generate` could not ask
  the engine for its limits there; it and `tests/coverage.py` also stopped at the first character a Korean console's code page
  cannot show, and escape it instead.

## 86. v6.7.0: `DLC:pack`

- **Bytes stay a `str`.** `DLC:hash` settled how a program holds bytes: a `str` (which holds any bytes, and is what `file_read`
  gives and `file_write` writes) or a list of whole numbers from 0 to 255. A type of its own for bytes would need literals, its
  own operators, a way to show it and a place in every function that takes text, for what a `str` already carries. `DLC:pack`
  takes and gives bytes the same way, so its results can be hashed, encoded and written without a conversion.
- **A format is a list of names, one for each field.** Python's `struct` writes a format as letters (`"<IhB"`), with the byte
  order of all of them in front: short, but each letter has to be looked up, and an error can only say "bad char in struct
  format". A name says the width, the kind and the byte order where the field stands (`u32le`), a format can be built with `add`
  in a loop, and an error names the field and its place in the list. One name alone is the format of one field, and gives its value
  rather than a list of one, since reading one field at a position is the most common call.
- **Every field wider than a byte says its byte order.** There is no field in the machine's own order, as C's `memcpy` and
  Python's `@` give: such a format writes different bytes on a big-endian machine, and the program that wrote them on a
  little-endian one is right only by accident. With nothing implicit, a program gives the same bytes everywhere.
- **Nothing is lost that the program did not choose to lose.** A number outside its field's range is an error, not wrapped round as
  a C cast would wrap it; a 64-bit value further from zero than 2<sup>53</sup> is an error when it is read, not rounded to a
  neighbour (such values are identifiers, nanosecond times and offsets, where a neighbour is a wrong value); a number too large for
  a 32-bit float is an error rather than infinity. The rounding of `f32` is not such a loss: choosing a 32-bit float is choosing
  seven digits. A float that is NaN or infinite cannot be read, because a program's numbers are always finite (every arithmetic
  result is checked); letting them in through one library would make every function that takes a number deal with them.
- **`bytesN` is exact, `strN` pads.** A field of raw data (a signature, a digest) has one length, and a shorter value is almost
  always a mistake, so it is refused. `strN` is the `char` array of C: a shorter text is followed by zero bytes, and reading stops at
  the first one. A zero byte inside the text would be lost when it is read back, so it is refused too: whatever `pack_encode`
  writes in a `strN` field, `pack_decode` reads back unchanged. The language has no `\0` escape, so without `strN` a program
  would have no short way to cut a name at its terminator.
- **`pack_length`.** `length` counts the characters of a `str`, which for bytes that are not text is not the number of bytes. The
  other way to count them, `length(hash_to_bytes(data))`, needs another library and makes a value of every byte, which stops at the
  collection limit (32 Mi items) well below the string limit (128 MiB).
- **What was left out.** Repeat counts inside a name (`"4H"` in Python): an array is a format list built in a loop, which needs no
  second syntax inside the names, and an error still points at a whole field. Fields of variable length, bit fields, the padding
  rules of C compilers, 24-bit integers and booleans: each is a step a program can write with the fields there are (a length, then
  `f"bytes{n}"`; `DLC:math`'s bit functions; `padN`; `bytes3`; `u8`). A function to cut bytes out of a `str` was not added either:
  a `bytesN` field at a position does it.
- **The bytes argument is shared.** `BytesArg`, which reads a `str` or a list of bytes, moved from `HashDLC.h` to `DLCCommon.h`, so
  that a build without `DLC:hash` still has `DLC:pack` and the other way round.
- **The failures are out of line.** The first version built each error message where the check was, and at `-O3` every one of
  them was inlined into the loops: the library came to 34.2 KB of `cuffc`. The checks now call a few cold functions
  (`badNumber`, `badBytes`, `badRead`, ...) that work out again what went wrong and build the message there, as `DLCCommon.h`
  does for the argument checks, and the library is 28.5 KB (GCC 15); a million `i16le` fields take about 0.06 seconds each way.
- **How it was checked.** Against Python's `struct` on 9,383 values and byte strings across the eighteen number fields: the ends of
  every range, small numbers, and for the floats random bit patterns, subnormal numbers and both byte orders. Every result agreed.
  The test builds a PNG chunk, whose CRC-32 is a known value, and the BMP file of `examples/20_bmp_image.cuff` was read back by
  Pillow pixel for pixel.
- **The runners skipped that example.** `tests/run.sh` and `tests/run.ps1` ran the examples whose names start with `0` or `1`, so
  a twentieth example would have passed by not being run. They run every example whose name starts with a digit.

## 87. v6.7.0: what a review for 32-bit builds and Windows found

- **A size worked out in 64 bits was cut to 32 on its way to the check.** `ensureStringSize` and `ensureItemCount` took a
  `size_t`, which is 32 bits wide in WebAssembly and on 32-bit Android. The first version of `pack_encode` passed them the size of
  its format, which is counted in 64 bits: 33 fields of 128 MiB come to 4,429,185,024 bytes, which in 32 bits is 134,217,728,
  exactly the limit, so the check passed and the fields were written past the end of the string. Both checks take an
  `unsigned long long`, so no caller can narrow a size on the way in.
- **An index past 2<sup>32</sup> found an item in a 32-bit build.** `resolveIndex1Based`, which every index, slice bound and
  `remove` at a position goes through, cut the position to a `size_t` before comparing it with the length: in WebAssembly,
  `items[4294967297]` of a list of three was `items[1]`. The position is compared as a 64-bit number. `str_pad_left` and
  `str_pad_right` cut a width past 2<sup>32</sup> the same way and gave a shorter string than was asked for; such a width is
  `E4-026`, as it is on a 64-bit machine. Three tests (`index_past_32_bits`, `pad_width_past_32_bits` and
  `pack_format_past_32_bits`) hold the behaviour. They pass on a 64-bit build either way and guard the 32-bit ones, which were
  checked by building the WebAssembly module for Node and running them there. Where a position moves an iterator it is a
  `ptrdiff_t`, not a `long`, which is 32 bits wide on 64-bit Windows; the collection limit had kept that from mattering.
- **A byte order mark on standard input.** `input()` drops one at the start of the first line it reads, as the tokenizer drops
  one at the start of a program and `cuffsh` one at the start of piped input. Notepad can save a file with one, and Windows
  PowerShell 5.1 writes one before what it pipes to a program when `$OutputEncoding` is UTF-8, so `type names.txt | cuffc
  script.cuff` gave the first name an invisible character that made it unequal to the same name typed in the program.
- **The Windows test runners sent one.** `tests/run.ps1` and `cli/tests/run_tests.ps1` start a program through .NET's
  `Process`, whose writer for standard input writes its encoding's preamble when the process starts. Under Windows PowerShell
  5.1 that encoding is the console's, which has a preamble on a console in code page 65001, so every program the runners
  started read a BOM first. The engine dropped it at the start of a script, so only the `cuffsh` check that pipes a BOM of its
  own failed (it received two). The runners give the process an encoding without a preamble (`StandardInputEncoding` in
  PowerShell 7; in 5.1 the console's input encoding is swapped while the process starts), and a command-line case in both
  runners checks that `input()` reads exactly what was sent.
- **`pack_decode` of a list looks only at what it reads.** It made and checked the bytes of the whole list on every call, so
  reading a list of 200,000 bytes two at a time did twenty billion conversions. It takes the items the format reads, and the same
  loop takes 0.016 seconds.
- **`csv_write` copied every field** into a new string before writing it. A `str` is written from where it is: 200,000 rows of
  four fields take 0.083 seconds instead of 0.093.
- **What was run.** AddressSanitizer and UndefinedBehaviorSanitizer with leak detection over the whole suite, and again with
  the cycle search at every step; ThreadSanitizer on the tasks test; the suite on the machine that dispatches through a `switch`
  and on the one that looks every name up at run time; `tests/fuzz.py` on 2,000 programs against each of those two builds and
  400 against the sanitizer build; and 16,000 random `DLC:pack` calls (unknown field names, values of every type, data of every
  length, positions past the end) on the release and the sanitizer build. Every run passed, the two builds agreed on every
  program, and the sanitizers reported nothing. The WebAssembly module, built for Node, ran the tests of `DLC:pack`,
  `DLC:hash` and `DLC:string` and the three 32-bit cases.

## 88. v6.7.1: what a review of the documentation and the engine found

- **JSON keeps every number.** `to_json` wrote a number as `print` shows it, in at most 15 significant digits, and the JSON page
  said that writing and reading again gives back an equal value. Both could not be true: `0.1 + 0.2` was written as `0.3`, and
  `123456789012345678` as `1.23456789012346e+17`, so an identifier or a time in microseconds came back as another number. A
  whole number short of 10<sup>15</sup> is still written as `print` writes it; any other is written with the fewest of 15, 16 or 17
  significant digits that read back as the same double (`numtext::formatExact`), as JavaScript and Python write JSON. `print`
  keeps its 15 digits, which is the language's display form. A fraction now costs one or two more conversions: 300,000 numbers
  with two decimals take 0.34 seconds instead of 0.19 on Windows, and 300,000 random doubles 0.86 instead of 0.21. `std::to_chars`
  writes the same text several times faster, and was tried, but in a statically linked `cuffc.exe` it brings libstdc++'s tables
  for it, 233 KB more; it was left out.
- **`math_round` rounds the stored number exactly.** It multiplied by 10<sup>digits</sup>, rounded and divided back, and the
  multiplication rounds too: `math_round(391759.450851423, 10)` gave `391759.4508514231`, a number that had no more digits than
  asked for came back changed in its last bit in 194 of 1,552 tries past 2<sup>52</sup>, and so the advice to round both sides
  before comparing could fail for large numbers. The rounded product can only be on the wrong side of a half by landing on the
  half itself, or, from 2<sup>52</sup> on, by half; `std::fma` gives the exact product's distance from the rounded one, which
  settles it, and from 2<sup>53</sup> on the number itself is the nearest double to the result. Compared with Python's `Decimal`
  on 24,000 numbers, exact halves and numbers past 2<sup>52</sup> among them, every result is the exact one. What rounding the
  stored number means, `2.675` to `2.67`, is documented with an example.
- **Case for the rest of Greek and Cyrillic.** `str_upper` and `str_lower` mapped the basic Greek and Russian alphabets, and the
  library page said Greek and Cyrillic: the Ukrainian `ґ`, the Kazakh `ө` and `ү`, the archaic Greek letters and the rest of the
  Cyrillic Supplement stayed as they were. They map now, in pairs. A capital that does not lower back to the letter (the symbol
  forms `ϐ` and `ϑ`, as `ı`, `ſ` and `µ` already) is left out, so that lowering what was raised gives the letters back; the final
  `ς` stays the exception it was. Compared with Python on every code point up to U+052F, with that rule, there is no difference.
- **A response's headers count against its size.** `DLC:network` bounded each header line and the body, but not the number of
  header lines or of trailers after a chunked body, and kept every one: a server that sent headers without end grew the client's
  memory for as long as the time limit allowed. The status line, the headers and the trailers together are bounded by the response
  size as well. A unit test feeds such a response a piece at a time; it fails without the change.
- **`DLC:filesystem` is registered as one kind of function.** Each of its thirteen functions was a lambda that captured the
  options, a type of its own, and `std::function` brought a copy of its machinery for each. They are plain functions bound to one
  shared copy of the options (`FilesystemFn`), as `DLC:hash` and `DLC:math` register theirs. The library's share of `cuffc` on
  Linux fell from 39.4 KB to 22.7 KB, and `cuffc.exe` is 17 KB smaller.
- **The usage text of `cuffc` and `cuffsh`.** `cuffsh --help` had two lines out of order ("appears" stood under the arguments) and
  both programs ended the line about arguments mid-sentence. `--root` was described as being for modules, though it is the folder
  `DLC:filesystem` is confined to too, and `--allow-private-network` named three of the ranges it opens.
- **How the documentation was checked.** By script, against the repository: every path written in a page (to a file that does not
  exist), every `Class::member` and `function()` (to one the code does not have, read from the class itself), the numbers written
  by hand, and the words that tell history (`now`, `up to 5.x`). It found pages that pointed to files the engine no longer has
  (`RegexAst.h`, `Width.h`, `SourceLocation.h`, `Session.h`, `ParseProgram.h`, a `tokenizer/` folder), the source map without
  `PackDLC.h`, `HardwareDLC.h`, `DesktopHardware.h` and `fuzz.py`, a class reference that said objects in a cycle are not freed
  before the program ends (they are, since 6.0.0), the WebAssembly calls given as two that return two fields where there are
  three that return four, `RuntimeError` for `CuffRuntimeError`, and history written into reference pages. The desktop IDE had no
  page of its own; it has one, written from its code. `.workflowignore`, which a release uses, is described with the workflows.

## 89. v6.8.0: any method and headers for `DLC:network`, and percent-encoding

- **One function, not one for each method.** `network_put` and `network_delete` would have needed the same two optional arguments
  as each other, and `PATCH` and `HEAD` would have been asked for next. `network_request(method, url, headers, body)` covers all of
  them; `network_get` and `network_post` stay as the short forms of the two common cases. The method is one of a list, so it needs
  no check for characters that would break the request line, and it must be in capitals, because HTTP tells `get` from `GET`.
- **Response headers are part of every result.** Sending headers without reading any is half a feature: `Location` after a
  `201`, `ETag`, `Retry-After` and paging links are all in them. They are a fourth key of the map that the functions returned
  already, so programs that read the other three are not affected. Names are in lowercase, since a map's keys tell
  case apart and HTTP's names do not. Repeated headers are joined as RFC 9110 allows, and `Set-Cookie`, which it exempts, by a
  line break, the one character that no value can hold. The joining appends in place; building each joined value as a new
  string would have let a server with a million short headers hold the program for minutes.
- **What a script may not set.** `Host`, `Content-Length`, `Transfer-Encoding`, `Connection` and the headers that go with them decide
  where a request goes and where it ends. Two answers to either question are how requests are smuggled past a proxy, and there is
  nothing a script could gain from writing them, so they are refused rather than ignored.
- **Headers and redirects.** Browsers and most clients drop `Authorization` (some also `Cookie`) when a redirect leaves the server, and
  keep every other header, which has leaked keys kept in headers such as `X-Api-Key`. The client cannot know which headers are
  secret, so it keeps the ones it knows are not, and drops the rest. They do not come back when the chain returns to the first
  server, since that server's part in the redirect may not have been its own doing.
- **Answers without a body.** The reader took a body's length from the headers alone. For a `HEAD` that length is of a body that is not
  sent, and a server that keeps the connection open (a `204` or `304` too) would have held the request until its time ran out.
  Interim `1xx` responses were returned as if they were the answer; they are passed over.
- **`hash_url_encode` lives in `DLC:hash`**, beside hex and Base64, because it is the same kind of thing: bytes written as text. It encodes
  everything but the unreserved characters, as `encodeURIComponent` nearly does, and knows nothing of the parts of a URL. Decoding
  does not turn `+` into a space: that is a rule of HTML forms, not of URLs, and a program that decodes a path would lose every plus sign.
- **What it cost.** The first version added 26 KB to `cuffc`, most of it string building inlined at `-O3` in code that runs once for a
  request. Marked `CUFF_COLD`, which compiles for size, the same code brings the library from 39.2 KB to 41.6 KB. Its functions are
  registered as one kind of callable, as those of `DLC:filesystem` are.
- **Four places where the work grew with the square of the size.** Every library function and the usual loops were timed at one size and at eight
  times that size; what took sixty times as long was looked at.
  - `loop each` over text that is not ASCII asked for a character's start, its end, and its start again. The text
    remembers the place it found last, and the third question went back behind it, so each character counted from the
    start: 200,000 characters took more than 40 seconds, and take 0.03.
  - Slices that overlap, and any loop that goes backwards, did the same. The first step back in a long text makes an index of
    every 64th character (four bytes each, a sixteenth of the text at most), and no place is more than 64 steps away. The index takes
    the room of the remembered place, so a `str` is no larger for it. Walking back byte by byte instead would need no index, but in damaged UTF-8
    it finds other characters than the walk forward does.
  - Adding to a text forgot how many characters it had, so a loop that adds and asks for the `length` counted all of it each
    time. The count is carried on, unless the text ends inside a character that the added bytes may complete.
  - `list_unique` compared lists, maps and objects pair by pair. They are kept by a hash (`valueHash`), and only those with the same hash are
    compared: 24,000 lists took 20 seconds, and take 0.01.
  - A response in many small chunks moved the rest of the buffer after each one; the buffer is dropped by halves.

  Taking items from the front of a list was found too and is as it was: a list is an array, and the copying is as fast as memory allows.
  It is in the known limitations, with the way around it.
- **A check for macOS that needs no Mac.** `tests/macos/compile.py` compiles and links every program for both kinds of Mac with Zig. Four faults
  were planted to see whether it is worth having (a flag and a header that only Linux has, a misspelt call in the `__APPLE__`
  code, and a function that is not in the system library): GCC on Linux accepted all four, and the check refused all four.
- **What was left out.** Varints, length prefixes and bit fields for `DLC:pack`: the second and third are two lines with what there is, and a
  varint has several incompatible forms, none of which a program here has needed. TLS would need a library of its own or the
  operating system's on each platform.

## 90. v6.9.2: what a review for safety and speed found

- **Text that grows as it is written passed the string limit.** `to_json` looked at the length before each value and never after
  the last, and an escaped control character is six bytes, so a string of 23 million of them became 138 million bytes of JSON
  (a report on GitHub, found by reading the code). `to_str` of a list, `csv_write`, the rest of the text after the last match of
  `replace`, and a message that quoted a whole value did the same in their own ways; `csv_write` of a row of a thousand references
  to one large field would have held all of it before looking. Each now checks before it writes: JSON and CSV at each character
  that grows, which is exact because only those grow; a display stops where the next piece would not fit, and says that it
  stopped, so `to_str` and an f-string refuse and `print` writes what fits. A message quotes 100 characters of a value.
  `from_json` of `[0,0,...]` could make a list past the collection limit, and `split` one item past it.
- **Three faults in patterns,** found by comparing the engine with Python's `re` on random patterns (`tests/regex_fuzz.py`, new):
  `split` ignored the pattern's flags; with `i`, a negated set took a letter whenever its other case was out of the set, so
  `[!a]` took `a`; and after an empty match the search went on one byte later, so `replace_all("가나", p"", "-")` put dashes inside
  the syllables and wrote broken UTF-8. With them fixed, 9,000 cases agree with Python and with the 6.9.1 matcher given the same
  three fixes, flags, captures and empty matches included.
- **A log line took the matcher thousands of times longer than its length.** LogSieve reads a line with nine `[any]+` captures
  between literals; each run went to the end of the line and tried the rest from every place it could end, and each try wrote
  the capture into a map keyed by its name. Three changes, none of which changes an answer:
  - Named captures have numbered slots, as numbered ones do; the names are put on at the end.
  - A run tries the rest only where the next byte is one the rest can begin with (`RNode::follow`, from the same table of first
    bytes that the search for a starting place uses).
  - Failures are recorded. A pattern has no back-references, so whether the rest of a Sequence that is inside no repeated group
    fits from a place depends on the place alone; it is tried once, from any starting place of one call. The record is made only
    once matching has backtracked 1,024 steps, and one for each 1,024 bits the record takes, and only for a text short enough that
    it stays under 4 MiB. Counting characters scanned instead of steps backtracked, as the first version did, made a record for
    every match of a `find_all` over a long text whose matches are long runs, and cleared it each time. The parser wraps every
    item in a repeat of exactly one, which is no repeat and does not count. A repeat of a group is left out, because the round it
    is in changes what follows.
  On 2,000 lines of an access log, LogSieve ran 13.2 billion instructions and runs 0.64 billion; on Windows 20,000 lines took 15 to
  18 seconds and take 1.1. A line of six captures that does not fit ran out of the step budget (`E3-101`) and now gives no match.
  The record was also checked by a build that makes it at the first step: 9,000 cases, no difference.
- **`xs = xs + [x]` copied the list every time,** so building one of 80,000 items that way took 21 seconds. It is added to in place
  under the rule that `t = t + more` has kept for text since 6.2.0 (items 80 and 82): only when nothing else holds the list. A
  `loop each` over it, a caller's argument, a second variable or an element all hold it and keep what they had; 20 cases of
  holders give the same output as 6.9.1 (`tests/cases/collections/list_append.cuff`). It takes 0.05 seconds.
- **An error from a library function is caught where it was called.** Unwinding into `runLoop`, the largest function of the
  engine, was most of the cost of an error. `callOther` offers it to the handlers itself (`catchInLoop`, with the stop count of
  the running loop kept in `loopStop_`). A program that catches 16,000 errors runs 16% fewer instructions; 17,000 instructions of
  each throw are libgcc's unwinder, which only avoiding the throw would save. The errors the loop raises itself (a division by
  zero) are thrown from it as before: making each of those sites hand over instead of throwing was judged not worth the change.
- **Instruction counts** on twelve programs, 6.9.1 to 6.9.2, GCC 15 on Linux: errors −16.3%, patterns −18.4%, the rest from −8.8%
  (loops) to +0.1% (JSON). The gains on loops, lists and calls (3% to 9%) come from how GCC now allocates registers in `runLoop`,
  not from a change to it, and may go the other way with the next change there.
- **The IDE's terminal** edits its input line as a text box does: a selection is replaced or deleted, Ctrl with Backspace,
  Delete and the arrows works on words, and a click puts the caret in the line. Only the part of a selection that is on the line
  is ever deleted; Tk's own Delete and Ctrl+X took a selection reaching into the output with it.
- **Tried and not kept.** Reading CSV fields a run at a time instead of a character at a time: 14% more instructions on short
  fields, which are most fields. Registering the remaining library functions as plain function pointers: the binary was the same
  size to the byte. `-ffunction-sections` with `--gc-sections`: 4 KB larger. What was kept costs 8 KB of the stripped Linux
  `cuffc`; the passes over a compiled pattern were 8.5 KB more before they were kept out of line.
- **Checked:** 3,000 random programs each give the same output on 6.9.1 and 6.9.2, and on 6.9.2's builds that look names up at
  run time and dispatch through a `switch`; 3,200 `csv_parse` and 600 `csv_write` calls on random input give what 6.9.1 gives,
  errors and their line numbers included.

## 91. v6.11.0: the formatter in the repository, one place for the version, and the installer

- **Where the formatter lives.** `cufffmt` was written in a repository of its own, built against a checkout of this one
  (`make CUFF=...`). It uses the engine's tokenizer, parser and syntax-tree printer directly, so each change to the grammar had to
  be matched by a change there, and each build of it had to name the engine it was built against. It moved to `formatter/`,
  beside `cli/`, with its own build scripts, tests, README and workflow, and the engine's version. A repository of tools (the
  formatter with the VS Code extension) was considered and not chosen: the extension is published to the editor's marketplace
  with versions of its own, and the formatter would still have depended on the engine's headers. The extension runs the
  installed `cufffmt` instead of carrying a copy.
- **Proof instead of rules.** The rules decide the indentation of each row and the space between its pieces; the checks decide
  whether the result is written. The input and the result must parse, give the same tokens (apart from `INDENT` and `DEDENT`)
  and the same tree as `ASTPrinter` prints it, differ only in whitespace, and format to themselves. The first version of the
  rules already passed on every program of the repository; the checks exist for the layouts nobody has written yet.
- **Rows, not statements.** The text is cut into rows exactly as the tokenizer reads lines, and no piece leaves its row. A
  multi-line string or block comment belongs to the row it starts on, so the formatter never has to know what is inside one.
- **The engine's indentation rules shape two of the formatter's.** A body must be deeper than the line ending in `do:`, so a
  header continued over lines gets its body two levels in. The parser finds an assignment by looking for `=` outside brackets,
  and a decrease of indentation inside its target ends that search, so lines there never move left.
- **One input when printing.** Printing several files one after another gave text that could not be told apart, so without
  `-i` or `--check` only one input is accepted.
- **The repository follows the formatter.** Two test programs wrote a slice as `t[1 ~ 3]` where the house style, as every page
  of the documentation writes it, is `t[1~3]`; they were formatted, and the formatter suite fails on any program under
  `examples/` or `tests/` that is not, apart from those listed in `formatter/tests/unformatted.txt` for a test about an unusual
  layout. The suite also rewrites the whitespace between the tokens of those programs at random and requires each rewrite to
  format back. The first version of that part skipped every program with a string or a comment, 170 rewrites, and so missed
  the whitespace beside them that real programs are full of; a small scanner now finds the literals and comments and leaves
  them alone. Four rewrites of each of the 309 programs make about 1,150, eight about 2,300; all formatted back, also under
  AddressSanitizer and UndefinedBehaviorSanitizer.
- **Everywhere a program is edited.** The npm package has `cuffFormat`, which returns the text or the reason it was refused;
  `wasm/` may include `formatter/`, and nothing else of a tool. The IDE has **Edit > Format Document** (Shift+Alt+F), which
  runs `cufffmt` on the editor's text and replaces it as one step of Undo, keeping the cursor; a file that does not parse or
  fails a check is left alone and the status bar says why. It finds `cufffmt` as it finds `cuffc`.
- **One place to set the version.** It was written in `cli/Version.h`, as the shell's, and in `npm/package.json`; `cuffc` had
  no `--version`. It is set in `VERSION.txt` at the root, one line, which the installer and the IDE's About box read.
  `engine/Version.h` keeps a copy as `cuff::kVersion`, with `kVersionMajor`, `kVersionMinor` and `kVersionPatch` read from it
  at compile time so that they cannot disagree with it; `cuffc --version` (new), `cuffsh`, `cufffmt` and the npm package's
  `cuffVersion()` print it. `npm/package.json` keeps the other copy, because npm reads nothing else. `sync-version.py` writes
  all three and the documentation check fails when a copy differs. Two ways were tried and left: the engine including the
  root file as a quoted string made `engine/` depend on a file outside it, which a host that copies only `engine/` would not
  have; and a file named `VERSION` in a folder on the include path stood in for the standard header `<version>` on a file
  system that ignores case, which the macOS compile check found when libc++ included `<version>`. The documentation check
  now fails when a file in `engine/` includes one outside it.
- **One workflow for each program.** The engine and `cuffc` have `Build and Test` and `Sanitizers`, `cuffsh` has `REPL Build
  and Test`, `cufffmt` has `Formatter Build and Test`, and the IDE has `IDE Build`, so a failure names the program it is
  about and a change to one program does not wait for the others' runners. The build of `cuffsh` without some libraries moved
  to the shell's workflow. The formatter's starts on changes to `examples/` and `tests/` too, since its suite reads them.
- **The installer** asks before a newer installed version is replaced by an older setup (a silent setup replaces it), and its
  uninstaller asks for a running CuffScript program to be closed instead of leaving its files behind (a silent uninstall stops
  with exit code 1). `cufffmt` is installed and put on the `PATH` with the other two programs, and the Start menu has a link to
  the documentation. Removing an install for all users leaves an empty folder in `Program Files`: Inno Setup's uninstaller
  does so on its own, and a setup for the current user, which runs without administrator rights, cannot remove it.
- **Found on the way.** `path::u8string()` is a `std::u8string` under C++20, so the formatter did not compile as C++20 or
  C++23; it uses `utf8OfPath`, as the engine does. A batch file checked out with LF line ends made `cmd` misread a line of
  `formatter\build.bat` (`'ORLEVEL' is not recognized`); `.gitattributes` gives every `.bat` CRLF.
- **The IDE in a folder it cannot write to.** Running an installed example under `Program Files` froze the IDE: on Windows
  `tempfile.mkstemp` treats a denied create as a possible name clash and tries other names thousands of times, on the GUI
  thread. The IDE creates its temporary files itself and gives up at the first refusal. Running from a temporary file in another
  folder was rejected, because `use ... from` and the file functions resolve against the script's own folder; a saved, unchanged
  tab runs from its file instead, and unsaved changes in such a folder are refused with the reason.

## 92. v6.11.1: speed where it was left, MSVC, a smaller IDE, and faults no test looked for

- **`cuffc` leaves its engine to the system.** `Engine::execute` destroyed the engine after the run, and with it every value,
  syntax tree and compiled function, one by one. A program that builds a large structure paid for it twice; in the regex and
  JSON benchmark it was 18% of the instructions. `cuffc` keeps the engine in a pointer that is never freed and exits; a leak
  checker sees it as reachable. An AddressSanitizer build still destroys it, so a fault in the teardown is still found. A host
  that calls `Engine::execute` or destroys its `Engine` is not affected.
- **Map lookups with a key the engine already has.** `ValueMap::has` and `remove` took a `std::string`, and hashed it again,
  where the caller held the key as a `str` whose hash is cached. `map_has_key`, `contains`, `remove ... from` and assignment to a
  full map pass the `str`. Instruction counts, 6.11.0 to 6.11.1, GCC on Linux: maps −4%, strings −7%, patterns and JSON −18%
  (from the teardown); calls, loops, lists, objects and the libraries within ±1%. The machine's loop had been tuned in earlier
  versions (items 65, 76, 90); nothing in it was found worth changing.
- **Scaling.** Each library function on lists, maps and text was timed at one size and at eight times it; all grew linearly.
- **MSVC.** The engine had been built only with GCC and Clang. With Visual C++ 14.5 (`/W4 /WX /permissive-`) it did not
  compile: the engine undefined `TRUE`, `FALSE` and `IN` after including `<windows.h>`, so that it could name tokens after
  them, and `<winsock2.h>` uses `IN` in its declarations. The tokens are `KW_TRUE`, `KW_FALSE` and `KW_IN`, and nothing is
  undefined. The rest were warnings: a local named as a member, `CUFF_COLD` already meaning `noinline` (C4141), the address of a
  local as the stack pointer (`_AddressOfReturnAddress` on MSVC), and the C library functions MSVC calls unsafe, which the
  programs use as the standard defines them (`_CRT_SECURE_NO_WARNINGS`, in the programs and not the engine). The libraries are
  named with `#pragma comment(lib, ...)`.
- **E4-017 on MSVC.** A nested run (`to_str` of an object with `to_str`, a default
  argument) that ran out of stack crashed with a stack overflow instead of reporting E4-017. MSVC runs a `catch` block as a
  funclet on top of the frames that threw and frees them when the block ends, so each nested run that caught the error and threw
  it again kept every deeper run's frames. Halving the stack budget did not help, since the frames are kept until the outermost
  catch. `runToEnd` takes the error as a `std::exception_ptr` and throws it again after the block. GCC and Clang free the frames
  before the `catch` runs, and keep the plain form. All 395 cases pass with the MSVC build; CI builds and runs it on Windows.
- **A smaller IDE.** The single-file IDE carried modules it never imports: `ssl` and `hashlib` with their OpenSSL libraries,
  `decimal`, `lzma`, `bz2`, `socket` and `unicodedata`. `secrets`, used for one temporary file name, pulled in `hashlib`;
  `os.urandom` does the same. The spec excludes them, and the Windows program is 23% smaller. An import check under `-I -S`
  showed that only `bz2` and `lzma` are tried, by `shutil`, which works without them.
- **Tried and not kept.** Linking `libstdc++` statically into the Linux `cuffc`: 0.4 ms less to start, twice the size. Link-time
  optimisation of the formatter: 1.4% smaller. `-Os` for it: an internal compiler error in MinGW GCC.
- **Faults no test looked for.** Issue #119 (`Transfer-Encoding: notchunked` read as chunked) had passed every suite, so the code was
  read again for what the suites could not show. What was found:
  - *Sets of characters beyond ASCII never matched.* `[가나]` was compiled to a set of its bytes, and the matcher then refused every
    character of more than one byte for a set that was not negated; `[!가]` matched `가`. Neither gave an error, and
    `regex_fuzz.py` had generated only ASCII sets. It generates others too.
  - *`[email]` took quadratic time.* For each possible end of the domain it looked back for the last dot and tested each letter
    after it, and none of that counted against the time limit: `find("a@b." + 200,000 letters, p"[email]")` took 26 s where the
    limit is 5. One pass over the domain gives every end, a run of characters is scanned once for all the starts inside it, and
    what is scanned is counted. The same search takes 6 ms.
  - *A response cut short was handed over as whole.* "The body is what arrived" had been a choice; a script cannot tell such a body
    from a good one, so it is an error, as a chunked body cut short already was.
  - *Connecting was not bounded by the whole request.* Each address had its own 5 s, so a name with many dead addresses could take
    longer than the 15 s for the request.
  - *The IDE emptied a script when the disk was full.* A failed write of the temporary file fell through to writing into the script
    itself, which truncates it first. Only a folder that refuses the file, or a script that cannot be replaced, leads there.
  - *A program that prints without end froze the IDE.* The window emptied an unbounded queue until it was empty, which it never
    was. The queue holds 64 pieces of 4 KB, and one turn of the event loop shows no more.
- **CI jobs without a machine.** GitHub gave the macOS jobs of three runs no runner, and the runs failed with no step run. A
  workflow starts such jobs again. It waits for the new attempt itself, since a run started with the workflow's own token starts no
  other workflow. For the same reason the runs of a pull request that the bot opened never call it, not even after somebody
  approved them, so it also looks for those on a schedule.
- **Checked:** 1,500 random programs give the same output on 6.11.0 and 6.11.1, and on 6.11.1's builds that look names up at run
  time and dispatch through a `switch`; the suite under AddressSanitizer and UndefinedBehaviorSanitizer, with cycle stress, and
  the task tests under ThreadSanitizer; 1,500 random patterns against Python's `re` under the sanitizers.

## 93. v6.11.2: what the full check of 6.11.1 found

After 6.11.1 every suite and random comparison was run at length, and the code was read once more. The suites passed; what follows
came from the reading and from trials made for it, and each has a test of its own now.

- **An answer before the request is sent.** The client had a phase that only wrote and one that only read. A server that refuses an
  upload answers after the headers and closes, or answers and stops reading. The first gave "connection error while sending the
  request", 20 times out of 20 on Linux with 3 MB; the second waited for the whole time limit. Both phases are one: it reads before
  each piece it sends, waits for either, and after a failed send goes on reading what has already arrived. When the server closes with
  unread data its system sends a reset. Linux still hands over what came before it. Windows discards it, so there some answers
  remain lost (8 of 40 with 3 MB, 13 before); a server that shuts its side down and reads on for a moment, as the common ones do,
  is read every time on both.
- **A probe before the error.** While connecting, the client asked for the socket's error and then whether the socket was ready. A
  connection refused between the two looked made. The order is reversed.
- **Reading a program was quadratic in three places,** found while the speed of the other changes was measured. A new name was
  compared with every name declared so far, a parameter with every parameter before it, and the place of each token inside an
  f-string was counted from the beginning of the literal. 90 KB of `{1}` in one f-string took 9 s to read, and `--timeout` does not
  cover reading. Names are looked through while there are at most 64, and have a table of bits by the name's number beside the
  list when there are more; a hash set did the same with 2 KB more code. The f-string goes on from the last place it found. A program of
  the largest size a source file may have, 16 MB, is read in about three seconds at most in each of the three shapes. 60 shapes of
  program were timed at one size and at four times it, read and run: all grow linearly.
- **CRLF.** A line break inside a string was one line feed, but not after a backslash, and not in a pattern: `p"a` + line break +
  `b"` did not match the same text in a file with CRLF. One function reads the characters of every literal. The table that
  places errors inside an f-string had its own reading and lost its way at the first CRLF, so an error in a long f-string was
  shown at its beginning; it uses the same function. A file with `\r\r\n`, which a program that converts line ends twice leaves,
  was refused after a blank line inside a block.
- **`endnote` behind code stays as it is.** The rest of the last line of a comment that began behind code belongs to the
  statement. Ignoring it, as after a comment on a line of its own, would have changed programs that work, so the reference says what happens.
- **`-0` from JSON stays `-0`,** as `JSON.parse` in JavaScript has it. The reference had said 0.
- **`./C:/x` is relative and `C:/x` is not.** Normalizing dropped the `./` and made one of the other. `DLC:filesystem` checks the
  path it is given, so nothing could be reached that way.
- **A field that begins with a byte order mark,** first in a CSV text, was read back without it. In quotes it is a field.
- **A junction is a link.** Python's `islink` says no for one, and `shutil.rmtree` refuses it, and the IDE's retry for files marked
  read-only took the refusal for such a file and swallowed it. The folder link stayed while the IDE said it was deleted. The IDE asks for the
  reparse tag, and the retry is only for the calls that remove something.
- **Size.** The engine's network steps are compiled for size as a whole. `cuffc` is slightly smaller than 6.11.1 with all of the above in it, and the
  benchmarks run the same number of instructions within 0.3%.
- **Checked:** 1,500 random programs give the same output on 6.11.1 and 6.11.2, and 400 on a build with AddressSanitizer and
  UndefinedBehaviorSanitizer; the suite on those builds, with cycle stress, with names looked up at run time, through a `switch`,
  without `network` and `hardware`, and with MSVC; the task, thread and network tests under ThreadSanitizer.

## 94. v6.11.3: letters and telephone numbers of every country

CuffScript handles text of every script, but three things had stopped short of it. `str_upper` and `str_lower` knew Latin up to Extended-A,
Greek and Cyrillic, so half of a Vietnamese word changed (`ếộữ ĐườNG`). The `i` flag knew English only. `[phone]` knew Korean numbers.

- **Tables in place of ranges written by hand.** The simple case mappings of Unicode 17 are 203 runs of letters for capitals and 185 for
  small letters, 12 bytes each. A look-up remembers the run it found last, or the gap before it, which answers for most of a text in one
  script. The tables come from the data of ICU 78 as Node.js has it, and agree with the ICU of Windows (Unicode 15.1) on every
  character both know.
- **The rule about capitals that do not turn back is gone.** `ı`, `ſ`, `µ` and `ϑ` used to stay as they were, so that lowering what was
  raised gave the text back. For Turkish that made `ışık` into `ıŞıK`, which is wrong in every language. They follow Unicode.
- **One form for all the cases of a letter.** With `i`, characters are compared by the small letter of their capital. A set gets
  the forms of its letters added when the pattern is compiled, from the tables a run at a time, so that `[!가-힣]` or a range over all of
  Unicode costs no more than a short one. The two cases can differ in length (`ß` and `ẞ`, `ÿ` and `Ÿ`), so a choice is compared a
  character at a time, and the bytes a match can begin with are those of every case.
- **English letters stay among themselves.** By Unicode's folding the Kelvin sign is a `k` and the long `ſ` an `s`. JavaScript without its
  `u` flag keeps them apart, and so does CuffScript: `p"[a-z0-9]+"i` is how programs check a name, and it must not start to
  accept characters that look like others. Patterns of English letters behave and cost exactly as before.
- **`[phone]` by shape.** It takes a country code after `+`, an area code in parentheses, numbers beginning with 0, and the few groupings
  without either that are in wide use. Dates, network addresses, and card and order numbers were the
  counter-examples: they decided that a plain run of digits is not a number, that after a hyphen no space follows, and that a number
  does not begin or end inside a longer run of digits. The last also ended an old fault: `find` took `234-5678-9012` out of a card number.
- **A search knows what a preset begins with.** `[phone]`, `[int]`, `[float]`, `[email]` and `[url]` were tried at every character. Skipping the
  places that cannot begin one makes `count` over a text of 1 MB 1.4 to 16 times faster.
- **`p"[url]"i` did not take `HTTPS://`.** The flag did not reach the scheme.
- **Checked:** 24,000 random patterns against Python's `re`, with letters of these kinds added to them; every pair of cases of every letter as a
  character, in a set and in a choice; 180,000 random numbers against a second implementation of the rule for `[phone]`; and a million
  searches with damaged UTF-8 under AddressSanitizer and UndefinedBehaviorSanitizer, with the same result with and without the
  skipping of places.
- **The tests were tested.** The new code was broken in thirty places, one at a time, to see which test notices. Five went
  unnoticed. One was a condition that another already covered, and is gone; the others have a test: bytes that are not a whole
  character in `str_upper` and in a choice, an area code that is too long, and the letters whose other case is an English one. The
  case tables are compared with JavaScript's by a hash in `regex_test.cpp`, so that a wrong entry cannot agree with itself.

## 95. v6.12.0: numbers that stay finite, and what reading and random programs found

- **`+`, `-`, `*` and `/` refuse a result that is too large,** as `**` and the libraries did. The four used to answer infinity,
  which a program could not write, test for or put into JSON, and which turned into "not a number" two steps later, far from the
  mistake. An `infinity` value was the alternative. It would have needed a literal, a display, rules for `%`, `math_*`, ranges and
  positions, and it helps nobody who has made a mistake; the usual reason to want one, a starting value for a minimum, is met by
  the first element. A number that comes from the host is held to the same rule where it enters. One inside a list is not looked
  at, which would cost time for every item, so what has to be ordered is checked by the two functions that sort.
- **One check for every arithmetic instruction.** The test for a divisor of zero went with it: a division by zero is not finite
  either, so the common path has one comparison and the slow path says which it was. Instructions counted by callgrind,
  6.11.3 to 6.12.0: pure arithmetic +11 %, library calls −7 %, lists −9 %, text −5 %, maps −3 %, calls −2 %. The gains come from
  `CUFF_SITE_LOC`, which held the machine's registers by reference and so kept them in memory; from argument lists that are used as a
  stack instead of being moved in and out of a pool; and from positions that are looked up without a call.
- **A constant protected less for `add` and `remove` than for `=`.** `KM["a"][1] = 5` was refused for a constant map `KM` and
  `add 5 to KM["a"]` was not. There were two conditions for one rule. There is one.
- **A declaration that failed kept what the name held before,** when it ran a second time in a loop: `number n = to_number(text)` with an
  `or_else` read the number of the round before. The name is `empty` whenever its declaration fails.
- **A field could take the name of a method the parent has.** The reverse was checked. The method was then out of reach.
- **Long numbers.** `strtod` compares every digit it is given, so a number of 400,000 digits took six seconds on Windows, whose C
  library also takes an exponent of five digits for an infinite one even where the digits before it make up for it. 768 digits and
  whether anything follows them decide any double, so a longer number is cut to those first. That something follows is kept by
  raising a last digit of 0 or 5, the only two that can be a halfway point: the obvious way, a further digit, is one the C library
  of Windows does not read.
- **`list_range(0, 0.3, 0.1)` stopped at 0.2 and `math_log(243, 3)` was not 5,** by the last bit of a division. Both know the answer
  that was meant when it is within the rounding of their arguments. A range of whole numbers has no rounding and is left as it is; the
  others were compared with exact decimal arithmetic, 12,000 of them.
- **`list_range(-0.3, 0.3, 0.1)` had another last digit on another processor.** The fourth item is the rounding of `-0.3 + 3 * 0.1`,
  and where a compiler may use a fused multiply-add the product is not rounded first: GCC and Clang do so for ARM, and for x86 with
  `-march=x86-64-v3`. The case that covers it passed on every machine at hand and failed in CI. The disassembly of builds that may
  fuse named seven places. In five of them joining changes nothing, since the numbers are whole or the rounding that follows takes the
  difference in. The other two are in `list_range` and go through `arith::product`. A compiler flag was the alternative. It has to be repeated in every build file,
  and a host that compiles the headers would not have it.
- **The path of a module ends at a space, or is in quotes.** The parser had joined the words of the line, so `./my lib` loaded `./mylib`, an
  `or_else` could not follow, and a folder called `end` could not be named. A folder with a space or a letter that is not English had no
  spelling at all; it is a `str` literal, a form the language has.
- **Inside brackets a line break is a space.** The parser skipped line breaks in thirteen places, one for each spot where somebody had thought
  of one, so a call could be broken after a comma and not after an operator, and a condition or a parameter list not at all. The
  tokenizer checked the indentation of such lines as if they opened blocks. It gives no token for a break inside brackets, and the
  thirteen places are gone. A bracket that is never closed swallows the next statement for the parser, so its error is placed at the end of
  the line that was left open. The formatter tells the start of a statement from the start of a row by the same rule.
- **One frame for a construct with a body.** `do:`, the body and `end` were written out ten times, three of them for the loops. A
  construct reads its header and shares the rest.
- **A brace inside a string inside an f-string is text.** `f"{names['}']}"` ended at the first brace.
- **`endnote` ends a comment only as a word.** `legendnote` did too. The rule was right in the documentation and at the other end of the word.
- **`cuffc ""` read its program from standard input,** because an empty name stood for "no name". It is a file that does not exist.
- **The formatter counted an `end` in the path of a `use` as the end of a block,** and moved what followed it to the left.
- **The IDE on Linux opened with six lines of editor,** and nothing but a look at its window showed it. Tk divides a window among
  its panes by the height each asks for, and on Linux it did so before the editor had asked. The terminal states a height of its
  own, and what is left goes to the editor.
- **Messages said "a empty value" and "a object".** A function writes the article. A class name that begins with U gets "a", because a
  name does not say how it is pronounced and `User` is more common than `Upload`.
- **One thing had several names in messages.** An object was an `object` in one and a `Player` in the next, and a constant that was added to
  was a "constant collection", a number too. An object goes by its class, as `type_of` has it, and a constant by its name.
- **Some hints could not be followed.** A library function without its `use` was to be "declared before this point", in a language where a
  function may be declared after its call; `string x = "a"` was to be mended with `class string`, which is an error itself; the hint for
  `for i in` proposed a declaration. The hint names the library, lists the types, or is left out, and a field or a method used
  without `self.` is recognised.
- **Four functions had no method** although item 55 gives one to every function of the core and of the string, list, map, math and json
  libraries that takes the value it works on first: `str_pad_left`, `str_pad_right`, `str_from_char_code` and `type_of`.
- **Two parameters of one name were `E2-001`,** where every other name declared twice is `E2-010`.
- **The reference was read against the engine.** Its statements that no example shows were turned into 990 small programs, each with the
  result or the error that the text promises. The language reference was wrong in one place, about an empty body on one line, besides the
  four methods above. The other mistakes were in pages that had not followed earlier changes (a map could "not be looped over directly",
  a later shell entry could declare a function again) and in the pattern reference, which did not know that `~` begins a pattern as an
  ordinary character, as `+` does.
- **Checked:** 32,000 random programs against a small interpreter written in Python from the language reference, which works out
  the output and the place of the error by itself; the same programs with their blocks on one line, with their functions in a
  module, with line breaks and comments at random inside their brackets (every program of the repository too, compared by its tree), and formatted from random spacing; damaged sources, on
  which the engine and the formatter have to agree whether they parse; 70,000 calls of the libraries against Python; every library
  function and operator with every mix of up to three of the largest, the smallest and the oddest values, after which no number
  may be infinite; the suite on GCC, Clang, MSVC and as C++20, in WebAssembly, under AddressSanitizer and
  UndefinedBehaviorSanitizer, with cycle stress, with names looked up at run time, through a `switch`, with fused multiply-add, and without libraries; and
  the task, thread, network and embedding tests under ThreadSanitizer. MSVC found the fault with the further digit, which no other
  build has.
- **The tests were tested.** The new code was broken in 37 places, one at a time. Five went unnoticed: a constant list changed under
  another name, a logarithm a little off a whole power, two messages, and a condition that changed nothing. The first four have a test and the
  condition is gone.

## 96. v6.12.1: parameters while typing, a menu of what there is, and an editor used by hand

- **The hint for a call takes its text from the reference.** `tools/docs.py` writes `ide/cuffide/functions.py`: names, libraries and methods from the
  engine, parameters and the first sentence from the tables a reader sees. All 165 functions had a row already; two rows that described
  several functions in one sentence were split. The two lists of names that the IDE kept by hand are gone.
- **The hint is drawn in the editor and is no window of its own.** A window without a frame takes the keyboard on some systems and floats over other
  programs on others. It opens at `(` and `,` and not when the cursor merely passes through a call, which would cover the text while reading.
- **Which call the cursor is in is read from the hundred lines above it.** Lines may break inside brackets, so a bracket left open far above would make
  everything a call; a line that begins with a word only a statement begins with ends that.
- **A method's receiver is typed by its declaration, by text.** Nothing is run or inferred. Where that says nothing, the candidates are listed.
- **Only the declaration that is shown is read in full.** Reading the parameters of all of them took 21 seconds in a file of 12,000 lines, and
  takes 30 ms this way.
- **One file of 7,800 lines became 28.** Faults hid in it: the same number for a new tab was worked out in two places, wrongly in both. The split was made
  by a script over the syntax tree, and every one of the 342 methods compared with the old one. Classes of their own for the parts, with references to one another in
  place of `self`, were the alternative; every part reaches the editor and the terminal, so it would have moved the ties and not cut them.
  What needs no window was cut loose. A scenario of some seventy steps, driven through both versions on Windows and Linux, gave the same output.
- **Twelve faults that using the editor showed.** Copying with nothing selected emptied the clipboard. Enter and Paste at the bottom moved the cursor out of
  sight. Undo took back every line typed since the last deletion, and needed two steps for a paste over a selection. Enter indented
  after a comment that ends in `do:` and did not after `do: note: ...`. Completion on a line with an emoji cut the text in the wrong place.
  Shortcuts did nothing with Caps Lock on, since Tk then reports the capital letter. The outline showed `(` for parameters on several lines, and took an `end`
  in the path of a `use` for the end of a function. A member called `end` had the colour of a keyword. The status bar counted
  an emoji as two columns, the Problems panel sent the reader to a menu that has no such item, and a new file beside six saved ones was called
  "Untitled 7".
- **Checked:** the IDE test on Windows and Linux; the hint, Enter, completion and Undo at 5,000 random places of the programs of the repository; pictures of the
  hint and the menus on both systems. The test hands keys to the bindings: sent through the window system they went to whatever window had the
  keyboard, and the test failed when somebody used the computer.

## 97. v6.13.0: speed

The aim of this version was speed alone, with every program behaving as before. Where the time went was measured first, on Windows and on Linux, and it was not where
earlier profiles, made on Linux, had put it. On the Windows machine a small `malloc` and `free` took 43 ns and copying a `std::shared_ptr` 30 ns, where Linux took 5 and 4: the C++ library of MinGW counts with a
locked instruction always, and glibc's does not while a process has one thread. A script that works with texts, lists or objects spent most of its time on these two.

- **Values of sixteen bytes with a count of their own** (`common/Ref.h`), in place of 24 bytes with a `std::shared_ptr`. The count is the first thing in what it counts, so copying a value is the same few
  instructions for every type. Hosts make lists and maps with `std::make_shared`, and the reference promises that this works: such a list is kept in a table by its `shared_ptr` while a value refers to it, and a value's list becomes a
  `shared_ptr` when one is asked for.
- **An allocator for the programs** (`ProgramAllocator.h`). Small blocks of the first thread come from a list for each size. A block's address says whether it is one of these, so no block carries a header.
- **The program's variables as operands.** A statement of the top level is compiled when it is about to run, when the place of its registers is known, so the distance from there to a variable can stand in the instruction. A
  loop at the top level had taken 14 instructions for what takes 7 in a function; most first programs are written that way.
- **Fewer instructions for each instruction.** The address of the machine code stands in the instruction. The position is written down only by what can fail. A jump has a form for each sense. The step budget and the deadline are one count.
  The remainder of two whole numbers is worked out with a division of doubles: 64-bit integers divide in 40 to 90 cycles on the processors of 2019 and before.
- **Calls.** A call that has once gone through its checks goes straight to the function, the class or the library function; a library function reads its arguments in the registers. A frame is 64 bytes where it was 80, the depth of calls and the number of frames are read from it
  instead of being counted, and a return looks only at registers that can hold something counted.
- **Registers that hold numbers** are found by a pass over the finished code (`Compiler::RegisterKinds`), and arithmetic on them does not ask for types.
- **The start.** `cuffc` on Windows took 19 ms for a program of one line, of which 11 are Windows starting any program. Loading `shell32.dll`, for the one function that divides the command line, took 4.3 of the rest, and the first question about a file 1.9: the C library reads the time zone from
  the registry before it answers. The programs divide the line themselves (compared with the function of Windows on three million random lines), and `cuffc` does not ask.
- **Smaller things.** `rows[i][j]`, `self.items[i] = x` and `add x to self.items` no longer copy the values on the way. `loop each` jumps back in one instruction. Numbers with a fraction are written ten times faster. `cuffc` on Windows collects the output for a file in up to 64 KB, for a tenth of a second at most, so that a script that is stopped from outside leaves what it printed; for a pipe or a console it
  does not, since somebody may be watching.

Milliseconds for a whole run, start included, 6.12.1 and 6.13.0, the best of several runs of the programs below on one laptop (Core i7-9750H):

| Program | Windows | | Linux | |
| :--- | ---: | ---: | ---: | ---: |
| | 6.12.1 | 6.13.0 | 6.12.1 | 6.13.0 |
| `print("hello")` | 21 | 14 | 6 | 6 |
| `fib(32)`, 7 million calls | 194 | 134 | 217 | 134 |
| 3 million calls with a default parameter | 114 | 73 | 102 | 72 |
| A loop of 8 million passes at the top level | 252 | 89 | 286 | 90 |
| The same kind of loop in a function | 304 | 123 | 346 | 140 |
| Mandelbrot set, 240 x 240 | 89 | 60 | 83 | 52 |
| Two matrices of 120 x 120 multiplied | 106 | 44 | 57 | 38 |
| Primes below 2 million | 213 | 160 | 245 | 193 |
| The queens on boards of 8 and 9 | 24 | 16 | 9 | 8 |
| Sorting, by the library and by hand | 101 | 69 | 98 | 68 |
| Building, indexing and joining texts | 221 | 67 | 121 | 69 |
| Counting words in a map | 172 | 81 | 87 | 62 |
| 400,000 counts in a map with text keys | 226 | 77 | 119 | 76 |
| 800,000 objects made | 266 | 97 | 154 | 105 |
| Methods and fields, 3 million calls | 201 | 96 | 158 | 108 |
| A binary tree of 30,000 objects | 89 | 45 | 66 | 45 |
| 3 million calls of library functions | 210 | 74 | 129 | 73 |
| Patterns and JSON | 178 | 102 | 136 | 106 |
| 200,000 lines of output into a pipe | 133 | 89 | 41 | 25 |
| Reading a program of 18,000 lines | 165 | 113 | 179 | 142 |

**Tried and not kept.** A build guided by a profile: no gain over the plain build. `-fno-gcse`, which GCC's manual recommends for such loops: none. Leaving out the test for a finite result where a constant cannot make it anything else: a host can put
an infinity into a list, and `xs[1] + 1` has to be the error it was.

**What it costs in memory.** A page of the allocator serves one size of block for good, so a program that fills the memory with blocks of one size, drops them and goes on with another size holds on to both: a program written for that, with texts of twelve sizes one after the other, peaked at 143 MB
where it had been 82. Programs that keep many objects need less than before (193 to 139 MB for 200,000 objects with a list and a map each), since values are smaller and blocks carry no header.

**Considered and not done.** A larger buffer for output into a pipe: the last lines before a long calculation would show later. Values of eight bytes, the type hidden in the bits that a double does not use: the
gain is in large lists only, and every reading of a value would change. The matcher for patterns was left alone, since the number of its steps is a limit that programs can see.

**What the checking build found.** The machine relies on a call beginning with nothing counted in its registers. A build that asks at every call (`-DCUFF_VM_CHECK`) showed at once that this did not hold: an expression such as `f("a" + x)` leaves a text in a register above the argument, which is the
callee's from then on. The compiler marks the calls where that can happen. Two programs were written for what else could go wrong: one whose expressions call functions that change the variables already read, and one that gives every place with a memory something else on each pass, a function declared again in a block among them. The
second failed on an early form of the settled calls.

**What a hunt for faults found before the release.** Programs made at random for this purpose (functions and methods that change what an expression has already read, places whose receiver changes, functions declared again, tasks, modules, and one engine that is given a program piece by piece by a host that sets variables in between)
were compared with 6.12.1, and the libraries with those of Python on 250,000 questions. One fault was of this version: a method that is not `pure`, called from a pure function, was refused the first time and ran from the second on, because the call was settled before the function that makes it was looked at. A call settles only where
every rule that depends on the caller holds. The others were older:

- A task's error was one object for every `await` of the task, and each added its calls to the same backtrace. Each `await` raises a copy.
- A row of some ten thousand tasks, each with the one before it in its result, overflowed the stack when it was let go. The result of a task that nothing else holds is a value of the `Task` like a field, and is taken apart with it.
- With no memory for a copy of the source text, `Engine::run`, `execute` and `parse` threw `std::bad_alloc` at the host, which is promised an `Outcome`; and a report that could not be written was empty. Refusing every allocation of a program in turn shows such places, and is a unit test.
- `file_move` on Windows failed now and then on a file just written, while a virus scanner had it open. It waits for that moment.
- Clang for Windows with MinGW's headers warned of the address of a local in `stackPointer`, and Visual C++ for 32 bits of a hash made narrower, which strict builds take for errors.

**Checked:** the whole suite (416 tests) on Windows and on Linux with GCC and Clang; under AddressSanitizer and UndefinedBehaviorSanitizer with `CUFF_VM_CHECK`; looking for cycles at nearly every step with every name looked up at run time; through a `switch` with `CUFF_FAR_GLOBALS`; and for processors with fused multiply-add. The task and thread tests under ThreadSanitizer. The cases, on 32-bit Windows and Linux, with musl, with Clang for Windows, and with Visual C++ (64 and 32 bits, and as C++20). The WebAssembly module on every case. Compiled without warnings for ARM (32 and 64 bits, Linux; 64 bits, Windows) and for macOS. Every case, example and error file, and some 25,000 random programs and sessions, against 6.12.1, on the builds made along the way: the same output and the same error reports, to the byte, except for what is listed as fixed. The libraries against Python on 250,000 questions. The remainder on more than 100 million pairs, and four million numbers with what printf writes.

## 98. v6.13.1: adding in place, wherever the value is

- **`xs + more` could change `xs`.** The rule of items 82 and 90 lets `+` add to a value with two holders when one of them is about to be overwritten with the result. It took the other for the register that the value had been read into, and did not ask. In
  `b.items = xs + more`, where `b.items` already holds the list of `xs`, the other holder is the variable `xs`: the list was added to where it is, and `xs` showed the change. The same happened to a text, and to a global assigned from a function's variable
  (`own = text`, then `text = own + "!"`). `soleHolder` begins with the question it had left out: the left operand has to be a temporary that ends with the `Add` (`kMoveSource`), or the register the result goes to. Everything else lives on and is a holder like any other.
- **`m["k"] = m["k"] + more` copied the value every time.** The `+` knew the places that `SetG` and `SetField` write, and not those of `SetIndex` and `PlaceSet`, so a list built inside a map took time with the square of its length. LogSieve keeps response times that way. `placeOverwritten` asks
  `replaceableAt` for these two, the search that the write itself does right after, so the two cannot disagree on where a place leads or whether it may be written. It also looks past the `GetG` that a function runs before it writes a field or an item of a global, which had kept `b.items = b.items + more` slow there.
- **A place is followed through maps** as it was through lists, without a copy of each step (`itemOf`). An assignment or an `add` to a place inside maps uses the same search.

40,000 items added one by one, on Windows: a list in a map or in a list, about 2,450 ms before and 20 after; a field of a global, written from a function, the same; a text of 400,000 characters in a map, 261 and 18. A plain variable, and a counter in a map, are as they were.

**How it was checked.** A build that never adds in place gives the right answer by construction. Random programs that assign and add among variables, globals, fields and items, with many of them holding the same value, printed the same with it as with this version, in the plain build and in the three that take the machine's other routes; 6.13.0 differed on some
of them. Comparing versions with each other had not found the fault, because both had it.

`t = t + a + b` still copies `t` once: the first `+` makes a value of its own, and what `b` calls may look at the place before it is written.

## 99. v6.14.0: joining several at once, queues, and searching a map

The operations of the language were timed at one size and at twice that size, some forty of them, to find what grows with the square of it.

- **`s = s + a + b` copied `s` on every pass.** Item 98 left this open: the first `+` makes a value of its own, and `b` may look at `s` before it is written. So the parts are put together, and added to `s` at the end. For a text that is the same
  whatever `b` does, since a text that somebody holds never changes: `JoinPart` keeps `s` in a register, checks each part against it as soon as the part is worked out, with the error and at the place of the `+` that it stands for, and
  gathers the parts; `JoinEnd` is the one `Add`. A list can change while `b` runs, so lists wait only when no later part can run code. Where the compiler knows that numbers are added it leaves the statement as it was. Where it knows nothing (`self.t = self.t + a.x + b.y`)
  a sum of numbers pays one more instruction, some 3% of a loop that does nothing else, so that a text built from fields and items does not fall back to copying. An `s` of less than 256 bytes, or a list of less than 16 items, is added to in turn as before: for one of a few characters, gathering cost a third more than copying. `s = f"{s}..."` adds the rest to `s` in `Concat`, under the rule of `Add`.
- **Taking the first item moved all the others.** Item 89 kept the plain array, since a structure of blocks would make an index dearer. `ItemVector` stays one array, and has the room it leaves in front: removing moves the shorter side, and the room is used
  again when the end is reached. It is as large as a `std::vector`, and the twenty programs of item 97 take the time they took. The cost is that `ValueList::items` is no longer a `std::vector` for a C++ host. It has the same members and converts both ways, so only code that names the type of a reference to it notices.
- **`loop each` over a map copied every key before the first pass,** so a search that stops early cost the whole map. A `KeyWalk` reads the keys in place. The map knows the walks over it, and gives them a copy of the keys before the first change to those; setting the value of a key that is there changes none.
  What a loop visits is as it was. The walk sits in a register inside an object of no class, which makes it end with the register however the loop is left. Lists are still copied: their items are open to a host and to every library, and there is no one place that could tell the loop.
- **A pattern that is only characters, such as `p","`, is searched for as text,** going from character to character as the matcher does, so that damaged UTF-8 gives the same matches. For the others a search no longer copies a `std::shared_ptr`, which on Windows is a locked instruction. `split`, `count` and `replace_all` with such a pattern take from a fifth to two fifths of the time.
- **`math_to_fixed`** puts its text together from whole numbers. `printf` writes the decimal mark of the locale, and rounds an exact half to even, where `math_round` goes away from zero. It agrees with Python's `decimal` on 180,000 numbers of every size.
- **`list_sort_by` takes a position,** which with `map_entries` puts a map in the order of its values. LogSieve had twenty lines for that. An option for descending order was left out again: reversing before and after keeps equal items in order.

Milliseconds on Windows, start included, 6.13.1 and 6.14.0:

| | 6.13.1 | 6.14.0 |
| :--- | ---: | ---: |
| 100,000 times `s = s + to_str(i) + ","` | 3,650 | 22 |
| The same in a map | 3,750 | 26 |
| The same in a field of an object | 4,520 | 25 |
| 100,000 times `s = f"{s}{i},"` | 920 | 20 |
| 40,000 times `xs = xs + [i] + [i]` | 9,300 | 20 |
| A list of 80,000 items emptied from the front | 3,100 | 25 |
| 10,000 times the first key of a map of 10,000 | 3,000 | 25 |

**How it was checked.** The checking build (`CUFF_VM_CHECK`) has no lower limits for the ways above, so the whole suite goes through them. Programs written at random for this (places that share a value, parts that change the place or fail, loops that change the map they walk, lists used as queues) printed the same with this version, with the checking build and with a build
that copies everything. Three mistakes made on purpose, a part's own text added to, a map that does not tell the loop, a list that waits although code runs, were found by them. The build that looks for cycles at nearly every step (`CUFF_CYCLE_STRESS`) showed that going through a list and a map by one generic function inside another cost the
search a third of its time without optimization, enough to pass the ten seconds a test has; the search reads both as an array.

## 100. v7.0.0: handlers by type, return types, and a check before the run

**A handler that does not take the error.** `print(1 / 0) or_else as NotFound e do:` gave `E4-020`, "cannot assign an Error value to NotFound variable", with the hint to use `any`: the error that had happened was gone, and the hint led away from it. The type of a
handler is now asked before the handler is entered. It stands in the handler table, so an error passes a handler that is not for it at the cost of a comparison, with its object not made and its place and backtrace untouched. A class that does not exist is still an
error of the handler (`E4-031`), or a misspelt name would silently catch nothing.

**Return types.** Four spellings were weighed. `func f(...) -> number` and `func f(...): number` bring a new sign or a new meaning for the colon, which ends a `do`. `func f(...) as number` reads well and makes `as` mean two things. `func number f(...)` is what a declaration, a parameter, a loop
variable and a handler already are: a type and then the name. The parser needs one token more of lookahead, since a type word before a `(` is the function's own name. Writers of the other forms get the right one in the hint. An unchecked function is as it was: the compiler emits `ChkRet` only for a function with a type,
and not where it can prove the value. The end of a body without a value is an error for every type but `empty`; giving `empty` silently would have made the declared type a promise that `find`-like code breaks without anyone noticing.

Methods keep one freedom: a child may declare another return type than its parent. A rule against it would have to compare every pair of methods, and the check does without: it follows a method only where no class can have replaced it.

**The check.** The engine raised every mistake when its line ran, so a misspelt name in the branch for a rare case was found by the first user who got there. What decided its shape:

- *Certain or silent.* The usual type checkers ask for annotations until they understand. This one stays silent until it is sure, and the sets of kinds make that the default: nothing has to be marked as unknown.
- *On by default, and it refuses.* A warning scrolls by, and the program then fails anyway.
- *Values are left alone.* `1 / 0` is as certain as `"a" + 1`, but it is how a test or an example raises an error on purpose, and a check that starts to calculate has no natural end.
- *Modules after they are loaded.* Reading them ahead would mean parsing files that the program may write itself first, and treating their names as unknown would switch the check off where it is needed most. Waiting for the last `use` costs only the statements above it, which run at once in any case. A module looked at by itself, as in the IDE, uses functions that the program or another module brings; trying the check on a real project of four files showed that at once.
- *The interpreter's own errors.* A value of the wrong type is made and handed to the code that complains about it. There is one text for each mistake, and a report without a counterpart in the run cannot be written by accident.

Of the 382 programs of the test suite and the examples, the check refused seven, six of them tests of the errors in question. In the documentation it found an example that assigned `empty` to a `number` in a handler which never ran.

A program of 6,000 functions and 48,000 lines, start included, takes 61 ms to read and run without the check and 66 ms with it; for `print("hi")` the difference cannot be measured. `cuffc` for Windows grew by 60 KB, 2.6%. The first version grew it by 100: sorting the reports with `std::stable_sort` alone brought 35 KB of code that moves
error objects about.

**Holding the check to its word.** The first way was random programs in which every statement is reached, so that a refused program has to fail. It cannot say anything about code behind a condition. So the checking build notes what the check would refuse and lets the program run: an instruction that was refused and does its work is an internal error. That covers every program there is, whatever its flow.
The last run of it, on 40,000 programs, found that `constant number PORT = ... or_else do: PORT = 80 end` was refused, though a constant whose declaration failed can be assigned to. Reading the code found what neither had: `global` in a handler, which holds for the rest of the call, was not seen by the code after it, and a method call with a leading dot inside `with` read an argument that is not there.

**Words of other languages.** `constant PI = 3` was answered with the hint that `is` compares, `x += 1`, `null`, `len(x)`, `for` and `xs.push(1)` with none. The words are in one table with what to write instead, and an undefined function that ends the name of a library function (`max`, `join`) is told so.

A word has its hint only where it can be meant that way: a variable called `text` or `size` that nothing declares is a forgotten declaration, and `None` or `break` is not.

**The size of a statement.** A statement of the syntax tree holds its node in place, so each takes the room of the largest kind. That was the function, and the return type added 56 bytes to every `x = x + 1` of a program. Functions, classes and loops are held apart, and a statement takes 152 bytes where it took 240. A program of
1.5 million statements needs 8% less memory than in 6.14.0, and reads faster by as much.

**Reports of long lines.** A report showed its line whole. With one report for a program that was bearable; twenty of them, for a program that a tool wrote on a single line of a megabyte, are 40 MB of text. Of a line of more than 300 bytes the part around the place is shown.

**How it was checked.** 9,000 random programs on each of four builds that take the machine's other routes, and 3,500 under the sanitizers, gave the same as the plain build. Of 3,000 without the new syntax, ten differed from 6.14.0, each in one line of a hint. Of 65,000 programs in which every line is reached, the check refused none that runs.

## 101. v7.0.1: names that may not be declared yet, and one error raised twice

**A second opinion.** Every random test of the engine compared it with itself: two builds, or the check and the run. What both have wrong stays unseen, and 7.0.0 had been through more than a hundred thousand programs that way. A small interpreter in Python, written from the language reference
alone, had been used once and put away. Taught the handlers for one class and the return types, it needed 1,500 programs to find the first difference, and it is now `tests/reference_fuzz.py`. Speed is no aim of it, so it can say each rule as the reference does: a scope is a dictionary, a task is a thread.

**An error raised again.** `fail err` made a new error out of one that the program had raised, reported at the second `fail`, while `err.line` still named the first. An error of the engine came back as the original, because its object kept a copy of it. Now every object that a handler receives keeps one.
The copy holds no reference to the object, which would hold itself. Both kinds take the same way through `failWith`, so the object is the same one afterwards for both.

An error object that is made once and raised in several places keeps the place of the first time for good. That is what `line` has always said, and what other languages do with the trace of an exception that is raised again.

**What the check took for certain.** A handler and a `with` block have names of their own. A name declared there, but behind a branch or later in a loop, was taken for that variable as soon as the declaration had been passed in the text. While the program runs, the name can still stand for a variable
outside, or for a member of the object, so `if false do: number xs = 5 end` in a handler had `add 2 to xs` refused, though `xs` was the list outside. The checker now keeps "may have been declared" and "certainly has been" apart, and the end of a branch or a loop takes the certainty back. At the level of a function there is
nothing outside that a name could mean, so there the first is enough, and mistakes there are found as before.

The checking build would have caught it: it stops when something works that was refused. No program that ran on it declared one name in two such places. The programs of `reference_fuzz.py` do.

**An audit that asked too much.** The same build stopped at `f()` in a loop when `f` gives a list. The register for the result is the first of the next call, and the result nobody used was still in it, which the audit took for a fault. Nothing was lost: whatever is written there first asks what it replaces. The audit leaves that
register out, and a new one stands where it matters, in the two operations that write over a value without looking.

**What the new audit found.** It soon stopped a program that made an object with too many arguments in a loop. `Name(a, b)` moves its arguments up by one register to put the object in front of them. When the call is then refused, they stay there, and the compiler, which had counted
on numbers in that place, writes the next one over a list without letting go of it. The leak checker cannot see that, since the list of all values that the search for cycles keeps still leads to it. The arguments are cleared on the way out, which costs nothing when the call succeeds.

**Pure functions and errors.** `fail "x"` was allowed in a pure function and `fail Error("x")`, which the reference calls the same, was `E4-029`: the `init` of `Error` sets a field. Making an error changes nothing that was there before, so it is allowed. An `init` of the program's own could be seen the same way, as long as it only sets fields
of the new object; that would be a new rule for `pure`, and is not decided here.

**The shell was built differently.** `cuffsh` had `-O2`, its symbols and its assertions, for no reason but its age. With the flags of `cuffc` the Windows program is 2.4 MB instead of 5.3, and runs programs as fast as `cuffc`.

**One list for the words, one for the flags.** A reserved word stood in three places: the kind of its token, the name of that kind, and the table of the lexer. A fourth place, the length of the longest word, would have made a longer one a name without a word of
warning. Signs and words are two lists now, and the rest is made from them. A flag of the engine stood in the code that reads it and in the text of `--help`; it is one entry with both.

**Tests that nothing could fail.** Given an engine that does nothing and ends with 0, three of the random tests passed: `depth.py` asked only that no program crashes, `check_fuzz.py` only that a refused program fails, and `fuzz.py` only that two builds agree. The runners took a case without an expected output for one that passed, an error
code from anywhere in the output, and on Windows a capital letter for a small one, since `-ne` of PowerShell does not tell them apart. Two of the error programs and one check of a unit test failed for another reason than the one they are named after. Every tool was then run with an engine that does nothing, one that refuses everything and one that crashes, and has to
fail with each. That takes a minute, and is worth doing for a new one.

**Not done: long paths on Windows.** A path of more than 260 characters needs the form `\\?\C:\...`. The library of MinGW does not understand it: `create_directories` never returned. A manifest would do, but only where the system has long paths switched on.

**Not done: programs for older Linux systems.** Four functions of the C library, `fmod` among them, bring its version 2.38, and GCC 14 brings its own. Linking the C++ library in doubles the program and still needs 2.38. Building on an older system is the way, and the installation guide says so.

## 102. v8.0.0: a constant is its whole value, and a range can be empty

**What a constant protected.** Three rules had grown side by side. A constant list was read-only under every name, but only at the top: `ROWS[1][1] = 5` worked. A constant map was protected at every depth, but only through its own name: another variable could change it. A constant object was protected like a map, so its own
methods and a `with` block changed it. Each rule could be explained, and nobody could remember which was which. The value carries the property now, all of it, whatever it is.

**Why it copies.** `constant list S = source` has always made a copy, so that `source` goes on being an ordinary list. The same reason holds for what is inside, and for objects. Making a shared object read-only in place would let a declaration in one corner of a program break a variable in another. Keeping a reference to the shared object and
refusing changes made "through the constant" was the old rule, and is what methods and other names got around. So the value is copied as far as others hold it, and a constant made from an object is another object. A program that wants a name for an object that goes on changing has variables for that.

**Why `copy` undoes it at every depth.** `copy` is shallow. A shallow copy of something that is read-only all the way down would be a list that can be changed, with lists in it that cannot, and the hint "make a copy to change" would be wrong one level deeper. What belongs to a constant cannot be told from a copy of it except by
trying to change it, so copying it takes nothing away. Ordinary values inside are shared as before.

**Tasks and errors.** A task has no fields, so there is nothing to protect, and it stays the one task. The engine writes into an error object that is raised: the place and the backtrace. For an error that belongs to a constant it writes into a copy.

**Constant fields.** The list in a constant field was read-only from the moment it was assigned, so `init` could not add to it, while the map in the field beside it could be filled. Both are finished when `init` returns.

**Where the mark is.** One byte in what every counted value begins with, where there was room. The check is a load from a cache line that the write touches anyway; no program of the twenty in the speed comparison became slower. The way through a value uses a list instead of recursion, since lists can be nested deeper than the stack.
The barrier that `placeSet` carried down a path to know whether it had crossed a constant field is gone: the value at the end knows.

**Two writes that ask nobody.** `x = x + more` adds to the old value where it is when nothing else holds it, and it was the assignment afterwards that refused the change. `self.name = self.name + "c"` in a method of a constant object would have changed the text and then raised the error. The optimisation looks at the mark of the object now, not only at that of the list.
It was found by asking, for every write in the interpreter, what comes before the check.

**A step for `loop repeat`.** `1 ~ length(xs)` runs twice for an empty list, first with 1 and then with 0. The reference said so, the FAQ said so, and the author of this note still walked into it while writing a program that draws a landscape. Counting down without being asked cannot be taken back without breaking every countdown there is. The step that was missing
anyway solves it: it has a sign, and with a sign the direction is no longer a matter of which end is greater.

The word `by` is not reserved, since it is a likely name for a parameter (`grow(number by)`). After an expression no name can follow, so there is no doubt what it means there. `1 ~ 10 ~ 3` would have needed no word, and nobody could read it. `step` was the other candidate; `by` sounds like `add ... to` and `remove at`.

An error at a position in something empty names the step, but only when the position is the variable of a loop that has none. The first version said it for every empty list, also for a slice of one, where it was noise. The IDE marks such a loop before it runs. That is no mistake and is not reported by the check, which says only what is certain.

**Where a program that computes spends its time.** The landscape program was profiled, not guessed at. A fifth of its instructions went into calling `math_floor`, `math_min` and the like: looking at the arguments, a value on the way in and out, a list of numbers for two of them, a handler for errors. The formulas are in a table now, beside what is wrong when they
have no value, and the machine works them out itself when all arguments are numbers. Taken together with constants on the left of an operator (`1 - t`, `2 * t`) without a register of their own, and a type check that also moves the value it checked, that program needs a quarter less time. A loop that does nothing but `x.floor()` takes a quarter less as well. For programs that do none of this no difference can be measured.

**Numbers that are not finite.** A program cannot make one, but a host can leave one in a list. The functions of `DLC:math` answered as their formulas happened to: `math_floor` gave infinity back, `math_sign` called NaN 0, `math_sqrt` spoke of a negative number, and `math_to_fixed` turned infinity into a whole number, which C++ does not define.
Putting the formulas in a table made the differences visible, and one check on all results made some of the messages wrong. The rule stands where library functions read a number now, and holds for all of them: a number they work with is finite. The machine's short way asks the same of the arguments by adding them up, one addition each.

**Smaller in return.** Registering a library function took the code for making a text, looking it up and assigning a `std::function`, once for each of some 150 functions. All of them go through one function now, and the program is smaller than 7.0.1 in spite of what was added.

**How it was checked.** The second interpreter learned the new rules first, and agreed on 10,000 programs at the first try; 7.0.1 differs on two of three of them. A model of shared values in Python, 9,000 programs of aliases, rings and copies, and one of ranges, were each compared with the engine. 5,000 programs without the new syntax and without constants that hold more than a number gave the same as 7.0.1,
every report included.

## 103. v8.1.0: names in brackets, and a sign that changes a place

**What was missing.** Two lines stood in nearly every program of more than a page: `self.balance = self.balance + amount`, where the place is written twice and can be written differently by mistake, and `list result = f()` followed by `result[1]` and `result[2]`, which have no name and no type. Neither needed a new idea, only a shorter way to write an old one.

**Brackets.** The declaration was there, and so was the list. `[number low, number high] = f()` is a list of declarations in the shape of the list that they take apart. Without the types it would have been an assignment to variables that exist, and then `[low, high] = ...` would declare in one program and assign in another, depending on a line further up. A type in front of a name always declares, here too.

**The same number.** Taking what is there and leaving the rest out would be convenient now and then, and hide the mistake the rest of the time. A slice says it in so many words.

**Loops over a map.** A loop gives keys, and the value was looked up in the body. Two names now take both. The values are those of the start of the loop, as the keys are, since a value that changed in the meantime under a key that did not would be neither one thing nor the other. So they are copied at the start. Reading each when its turn comes would save that, and a removed key would have no value to give.

**Not in the fields of a class.** A field has a default that is worked out for each object, and one list for several fields would have to be worked out once and handed around. Nobody asked for it.

**Once.** `xs[next()] += 1` calls `next()` once. The tree holds the long form, with a node in place of each index on the right that stands for "what the index on the left gave" (`AgainExpr`). So the compiler, the check and the second interpreter get the arithmetic, its errors and its fast paths without a case of their own, and the bytecode of `x += 1` is that of `x = x + 1`.

**An old fault, found by the new statement.** `g[1] = g[1] + g` adds a list to one of its own items. The old value is held by nothing but the place, so the engine added to it where it was, and the list `g` that was being added held that very value: the result contained itself. 8.0.0 gives the same wrong result for the long form. The second interpreter found it once the generated programs had `+=` in them, which writes such lines more often than people do. What is added is now looked through for the old value first. It has to be walked to be added anyway.

**Cold code.** The first version was 25 KB larger than 8.0.0. The largest single part was the function that reads the names in brackets, compiled for speed. Code that runs once or hardly ever is marked `CUFF_COLD` and compiled for size: with the table of the libraries and the printers of `--ast` and `--bytecode` marked too, next to nothing was left of the growth. Two attempts failed.
The functions that register a library contain the library's own functions, and became larger. And marking the one that reads the command line made programs that build lists half as fast: GCC takes what is called only from cold code for cold as well, and everything is called from there. The mark belongs on leaves.

**The IDE: a window that came back black.** Windows throws the picture of a minimised window away. When the window comes back, it is black until each of its widgets has drawn itself again, and the system fades it in over that time. On an idle computer that is some 30 milliseconds of black, on a busy one it can be seen well. Nothing in the IDE was slow. The window is made invisible while it is minimised, and shown
when Windows says that nothing is left to draw. The first attempt showed it when Tk had nothing left to do. That is earlier than it seems, and made it worse: 50 milliseconds of a completely black window. Only a program that looked at the real screen every few milliseconds told the two apart. A style that lets the system draw all widgets at once (`WS_EX_COMPOSITED`) made Tk hang.

**The IDE: no cursor, whatever is clicked.** A window can be the active one while no window has the keyboard, for example when it was minimised and is brought back without being activated, as by showing the desktop twice. Tk then takes its program for one in the background. It remembers the widget that was clicked and gives it nothing, and Windows sends no message, since the window is active already. Minimising it once
more helped. The IDE asks for the keyboard when it is clicked in this state, and looks for the state itself.

**The IDE: the list of problems** was a table, which cannot break a line. It is a text, where that and copying come for free.

**How it was checked.** The second interpreter and the generators of random programs learned both statements; three rules broken on purpose in the engine were noticed. At first one was not, the index that is worked out once, because the generated indexes had no effects; they call functions now. 36,000 random changes of places deep in lists, maps and objects were compared with the same change written out by hand
with a variable for every step.

## 104. v9.0.0: modules with variables of their own

**What was wrong.** When a module had run, its variables were copied into the scope that wrote `use`, and `global` in its functions found the copies among the variables of the program. That was simple to build, and had four consequences:

- A module that called its own function while it was still running got "undefined variable": there was no copy yet. The same file worked when it was run by itself.
- The program could change what the module relied on without meaning to, by using a name of its own that the module had too.
- Loading a module replaced a variable of the program, type and all, without a word.
- `use` in a function copied into the function, where `global` does not look, so functions of the module failed.

The limitation was documented, and put off since running programs would change. Splitting a program of some 1,200 lines in two showed that everybody who does that meets the first one.

**One table for each module.** The function knows the text that it stands in, and the text knows its table. `global` is a slot of that table, found when the function is compiled, so a call costs nothing more than before. This is how Python does it. It needs no closures: which table a function has is settled by where it is written, not by what was running when it was made.

**Reading from outside.** The other half of the change is a way to name a variable of a module. `price.rate` says where the value comes from and cannot meet another name. Functions stayed as they were: writing `price.with_tax(...)` would have changed nearly every program with modules, and this changes those that read a variable of one.

**One meaning in a function.** The names after `use` are known before anything runs, so the parser can tell that `price` is a module, and refuse a function that also has a variable of that name (`E2-011`). The first version asked only whether the variable had been declared above, in a block that was still open. But a variable that an `if` declares is there after the `if`, and one that a
loop declares is there in its next round, so `price.rate` was the module's in places where a reader, and every other use of the name, meant the variable. The rule for the whole function is shorter and has no such holes. It is only about `price.something`: a parameter `price` in a file that uses a module `price` is no mistake by itself, and refusing it would have broken programs for nothing.

**`with`.** A member of the object is found before any other name there, and the first version made an exception for modules, since the parser cannot know the members. A program for 8.1.0 that read a field of a field in a `with` block would have read a module instead, without a word. The machine asks the object now, in `with` blocks only.

**What a name stands for can change** in few ways, and each was wrong at first. A module that fails has to leave its name as it was. A second module of the same name makes it ambiguous, also in a function that is running at that moment. Functions that had been compiled before went on reading what they had found. So a name is only settled, and compiled as an ordinary variable, when nothing
can change it any more: the module has run to its end, and the text has no `use` of its name with another path. Everything else asks at run time.

**Speed.** That a module's variables are final once it has run is also what makes them fast. At the top level of a file, `s = s + sound.RATE * i` is the same two instructions as with a variable of its own, types included; a function has one load more, as it has for `global`. Programs that compute take as many instructions as with 8.1.0, and reading a large program takes 1% more.

**The program's own file.** A module could always `use` the file of the program, and then that file ran a second time. Since functions are found by their names alone, those of the second copy took the place of the first. That went unnoticed as long as all variables were in one place. With tables of their own the program's functions would have worked on the variables of the copy. The engine is told
which file the program came from (`Config::scriptFile`), and its name stands for the program's own table. It is also the one way for a module to read a variable of the program, and says so where it happens.

**Less in the machine.** A name in code with a `use` could be anything the module brought along, so such code was compiled with every name looked up, its frame had a list of extra variables beside it, and the check gave up on functions that load a module. All of that is gone. The check knows more as well: no variable of a top level can come from elsewhere, so `cuffc --check`, which loads no modules, reports one
that is missing in a program that uses some, and in a file that only declares.

**Hints for older programs.** A program that reads `rate` is told that it belongs to the module `price` and how it is read, and a module that reads a variable of the program is told to take it as an argument.

**How it was checked.** The second interpreter learned modules: half of its programs have one or two, with variables of the same names as the program's, loaded at the top, in blocks and in functions, in circles, and failing now and then. Two of the three module names are names of fields as well. It finds the faults of the first version.

## 105. v9.0.1: modules that fail, and patterns that remember sooner

**A class that stood in its own way.** A module can fail after its classes have been declared, and the error can be caught. Loading it again then ended with "class 'Box' is already declared", and so did loading another module in its place. Functions never had the problem, since a later one replaces an earlier one. The classes of a module that failed are marked now, and the next class of that name takes the place.
The old one is kept, because instructions remember a class by its address, and because objects of it may live on. Two things that were settled when a name could only ever mean one class had to be looked at: a call of a class that had been found to need no check of its arguments, and the check before the run, which now takes such a class for unknown.

Giving up the functions and classes of a failed module altogether would have been tidier. But functions have always stayed, and a program that catches the error may call them.

**A name for the wrong attempt.** When `a` loads `b`, and `b` uses `a`, then `b` reads the variables of `a` while `a` is still running. If `a` failed after that and was loaded again, `b` went on reading the first attempt, while the functions it called were those of the second. Its name leads to the second now.

**An `or_else` behind a declaration.** `func f() do: ... end or_else do: ... end` declares `f` when the line runs, as in a block, but the check before the run knew nothing of it and reported every call. Behind a class the whole class was lost without a word, since classes are collected from the statements themselves. The function is known to the check now, and the class is refused: it is declared before anything runs,
so the handler could never be used, and who writes one most likely expects it to guard the methods.

**How they were found.** The first came from a note, the second from reading, the third from a new tool. `tests/coverage_fuzz.cpp` changes texts at random and keeps what makes other code run. It took two minutes to find what 100,000 programs made from rules had not. It also found that a line of an HTTP response of exactly the longest length was read or refused depending on how it was cut into packets.
Clang's libFuzzer does the same with more skill, but needs a library that is often not installed; GCC's `-fsanitize-coverage=trace-pc` needs none, and the search is a hundred lines. The second interpreter learned that modules can fail the first time and have classes; of 2,500 programs, 9.0.0 then gets 73 wrong.
It had a mistake of its own: a task that a function returns (`return f()`) is kept by someone, even if the statement that called the function lets go of it, so its error waits for the end of the program. One program in some 25,000 showed it, and the engine was right.

**Patterns.** LogSieve, a log analyser written in CuffScript, spent four fifths of its time matching one pattern with nine captures. Three things were done again and again:

- `[any]+` read to the end of the line from every place where the capture before it could end. The end of a run of ASCII characters is remembered, as that of a preset was already.
- From there every place back to the start was asked whether what follows fits. Most often that is a single byte, which is looked for eight bytes at a time.
- The record of failures (item 90) was made after 1,024 steps. On a line of 130 characters it costs no more than a few steps, and it is made after 64 now, or once the steps are worth more than it costs on a long text. For very long ones the limit is the old one, so that no pattern reaches the step limit that did not before.

A single character is a repeat of exactly one to the parser, and went through the whole code for repeats; the counters of steps, of time and of depth were three separate pieces of bookkeeping, and the depth of the stack asked a thread-local variable each time, which is a function call with MinGW. Together, analysing a log takes 2.7 times fewer instructions on Linux and less than half the time on Windows. Other patterns
take 3% to 20% fewer, `[email]` 6% more. 162,000 random patterns gave the same answers as in 9.0.0.

**Size.** Code that runs once for a class, a module or a path is compiled for size: 20 KB less in `cuffc` for Linux, 25 KB for Windows, with no program slower.

## 106. v9.0.2: a range that ends with `count`

`loop repeat number i = 1 ~ count by 1 do:` was a syntax error, with the advice to write `count(text, by)`. `find`, `match`, `replace`, `split` and `count` had a syntax of their own once, and one of them with an operand right behind it is still met with what to write instead. `by` came later, is an ordinary name to the lexer, and so looked like that operand.
It is none, and neither is a `step` written in its place, which has an advice of its own. The five words were tried as variables in the other places where a name has a word behind it (`to`, `from`, `is`, `matches`, `or_else`), and none of those is refused. The mistake came to light in the program that composes songs, which counts notes.
