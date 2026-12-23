# Limits

CuffScript is built to run code you did not write, so everything a program can make unboundedly large or
deep has a limit. Exceeding one is never a crash: it is an ordinary [error](errors.md) with a code, which
a script can handle with `or_else` where the error is catchable.

The values below are the engine's defaults. They are defined in `engine/common/Limits.h`, and this page is
generated from that file, so it is always the current truth.

<!-- BEGIN GENERATED: limits-table -->
_This table is generated from `engine/common/Limits.h` by `tools/docs.py`. Change the source, then run `python3 tools/docs.py generate`._

| Limit | Value | Raises | What it is |
| :--- | ---: | :--- | :--- |
| Source size | 16 MiB | [`E2-009`](errors.md#e2-009) | The largest program, module file or shell entry. Each file is measured on its own. |
| Nesting depth | 512 | [`E2-008`](errors.md#e2-008) | How deeply code may nest: blocks, parentheses, brackets, call arguments. The parser recurses on the native stack, so this also stops hostile input from exhausting it. It is checked against the stack that is really available as well, so on a very small stack it can trigger sooner. |
| Expression length | 10,000 | [`E2-008`](errors.md#e2-008) | How tall one expression's tree may be: the operators, indexes and slices in one chain such as `a + b + c`, or the levels of nested expressions. Long chains are evaluated and freed without recursion, so this does not depend on the stack; it bounds the memory and time one expression can cost. |
| Call depth | 1,000 | [`E4-017`](errors.md#e4-017) | How many function calls may be active at once. A call takes a frame of the bytecode machine and no native stack, so this is the limit that ends runaway recursion, whatever the function's body looks like. |
| Stack budget ceiling | 64 MiB |  | The most native stack the engine may use, however much the host offers or an embedder asks for. |
| Default stack budget | 4 MiB | [`E4-017`](errors.md#e4-017) | The engine's native stack budget when the real stack size cannot be determined (8 MiB in WebAssembly). When it can, the budget is derived from it instead: everything but a safety margin, up to the ceiling above, and never more than the thread really has even if a larger budget is configured. A program's own calls do not draw on it. What does is work that nests inside the engine: the compiler following nested blocks, an object's `to_str` run while a value is shown, a field's default value that makes another object, a module that loads a module. |
| String size | 128 MiB | [`E4-026`](errors.md#e4-026) | The longest string a program can build. |
| List and map size | 32 Mi (33,554,432) | [`E4-026`](errors.md#e4-026) | The most elements one list or map can hold. |
| Value nesting in output | 1,000 |  | How deeply nested lists and maps are written out when printed or converted to text; anything deeper is shown as `[...]` or `{...}`. |
| JSON nesting | 200 | [`E4-025`](errors.md#e4-025) | How deeply nested the text `from_json` reads, or the value `to_json` writes, may be. |
| Tasks | 1,000,000 | [`E4-026`](errors.md#e4-026) | How many tasks may exist at once that have not finished: those that have not started yet, and those that wait. |
| Waiting tasks | 10,000 | [`E4-026`](errors.md#e4-026) | How many tasks may be waiting at once (for another task, for `time_sleep`, for a network answer). A task that has started keeps its variables until it finishes, which one that has not started does not. |
| PBKDF2 iterations | 10,000,000 | [`E4-025`](errors.md#e4-025) | The most rounds `hash_pbkdf2_sha256` may run: its iterations times the 32-byte blocks of the key it derives, so the usual key of 32 bytes may have this many iterations and one of 64 bytes half as many. Ten million take some six to nine seconds on a current desktop computer, and the time limit is looked at only when the call returns. |
| PBKDF2 key length | 1 KiB | [`E4-025`](errors.md#e4-025) | The longest key, in bytes, `hash_pbkdf2_sha256` may be asked to derive. |
| Sleep | 86,400,000 | [`E4-025`](errors.md#e4-025) | The longest `time_sleep` may be asked to wait, in seconds (1000 days). |
| Class inheritance depth | 64 | [`E4-026`](errors.md#e4-026) | How many parent classes one class may have in a chain (`extends` of `extends` of ...). |
| Members per class | 1,024 | [`E4-026`](errors.md#e4-026) | The most fields and methods one class can have, counting the ones it inherits. It also bounds the size of every object of that class. |
| Classes | 4,096 | [`E4-026`](errors.md#e4-026) | The most classes a program can declare, modules included. The built-in `Error` class does not count. |
| Module nesting | 64 | [`E5-007`](errors.md#e5-007) | How many levels of modules may import other modules. |
| HTTP connect timeout (ms) | 5,000 ms | [`E4-028`](errors.md#e4-028) | How long `DLC:network` waits to connect. |
| HTTP total timeout (ms) | 15,000 ms | [`E4-028`](errors.md#e4-028) | How long one `DLC:network` request may take in all. |
| HTTP response size | 8 MiB | [`E4-028`](errors.md#e4-028) | The largest response `DLC:network` accepts, as the body and, separately, as its status line, headers and trailers. |
| HTTP redirects | 5 | [`E4-028`](errors.md#e4-028) | How many redirects `DLC:network` follows. |
| Pattern group nesting | 64 | [`E3-011`](errors.md#e3-011) | How deeply the groups of one pattern may nest. |
| Pattern size | 64 KiB | [`E3-011`](errors.md#e3-011) | The longest pattern. |
| Pattern repeat count | 100,000 | [`E3-004`](errors.md#e3-004) | The largest count in a repeat such as `[num]100000`. |
<!-- END GENERATED: limits-table -->

## Budgets you choose

Two limits are off unless the host or the person running the script sets them:

| Option | `cuffc` / `cuffsh` flag | `Engine::Options` | Raises |
| :--- | :--- | :--- | :--- |
| Steps | `--max-steps <n>` | `maxSteps` | [`E6-001`](errors.md#e6-001) |
| Time | `--timeout <ms>` | `timeoutMs` | [`E6-002`](errors.md#e6-002) |

A step is one loop iteration or one function call. The clock is checked every so often rather than at every
step, and not while a library function computes, so a run can pass its timeout: by a moment in the script's own code, and by as long as
the call takes when one library function works on something very large. See [Running untrusted scripts](../guide/untrusted-scripts.md#time-and-memory) for why a host that runs
untrusted scripts should always set both.

## Stack and recursion

Two limits stop runaway nesting, and they guard different things. The **call depth** counts the calls that
are active: a call takes a frame of the engine's bytecode machine and no native stack, so every recursion
ends at the same depth, whatever the function's body looks like. The **stack budget** bounds the native stack
that the engine itself uses for work that nests inside it: an object's `to_str` that shows another object, a
field's default value that makes another object, a module that loads a module. Either way the error is the
same, `E4-017`, and it can be caught.

The stack budget is derived from the stack the thread really has, so the engine is safe on a thread with a
small stack. A budget that is configured larger than the thread can back is reduced to what exists. How
this is done, and why a long chain such as `a + b + c + ...` does not use stack in proportion to its length,
is explained in [Resource limits](../internals/resource-limits.md).

## Internal values

These are not limits a script meets directly; they are the numbers the limits above are built from. They are
listed so that the relationships between the limits can be checked, and they are checked at compile time (see
the end of `Limits.h`).

<!-- BEGIN GENERATED: internal-limits -->
_This table is generated from `engine/common/Limits.h` by `tools/docs.py`. Change the source, then run `python3 tools/docs.py generate`._

| Value | Setting | What it is |
| :--- | ---: | :--- |
| Parser stack per nesting level (`kParseStackBytesPerLevel`) | 4 KiB | Native stack the parser is assumed to need for one level of nesting. |
| Parser stack margin (`kParseStackMargin`) | 262,144 | Stack left untouched when the parser sizes its own budget from the stack that is really available. |
| Parser stack budget (`kParseStackBudget`) | 2304 KiB | Native stack the parser may use at most: a full nesting depth plus the margin. |
| Nested runs in WebAssembly (`kMaxNestedRunsWasm`) | 100 | How many runs of the machine may be inside one another in WebAssembly: an object's `to_str` that shows another object, a default value that makes an object whose default value makes another. Natively the stack budget above bounds this; WebAssembly runs on the JavaScript engine's stack, which cannot be measured, and deeper would end in a JavaScript RangeError instead of E4-017. |
| Stack per nested engine call (`kNestedCallStackBytes`) | 3 KiB | Native stack one call that the engine makes from inside the machine is assumed to need at most: an object's `to_str` run while a value is shown, or a default value that makes another object. Measured at about 1.1 KiB and 1.6 KiB; this leaves headroom for other compilers. |
| Pattern match depth (`kRegexMatchDepth`) | 3,000 | How deeply one attempt to match a pattern may nest: a repeated group, such as `(ab)+`, nests once more for each repeat (a repeated single character does not). Deeper is E3-103. In WebAssembly it is 240: the JavaScript engine's stack, which it runs on, is far smaller than a native thread's and cannot be measured, and deeper would end there in a JavaScript RangeError instead of the error. |
| Pattern cache size (`kMaxRegexCacheEntries`) | 512 | Compiled patterns kept for reuse; the cache is emptied when it fills. |
<!-- END GENERATED: internal-limits -->
