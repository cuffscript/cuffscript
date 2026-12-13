#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Every resource limit the engine enforces, with what it protects and what happens when it is exceeded.
//
// docs/reference/limits.md is generated from this file (tools/docs.py), so the two cannot drift apart. A constant
// is documented by a comment block written directly above it:
//
//     // @limit <title> | <error code, optional>        a limit users can run into
//     // @internal <title>                              a derived or tuning value
//     // <description, one or more lines>
//     constexpr ... kName = value;
//
// After changing a value or a description, run `python3 tools/docs.py generate`; CI fails if the page is stale.
//
// Limits that depend on one another are tied together by the static_asserts at the bottom of this file, so
// changing one number cannot silently break a guarantee another one makes.

namespace cuff::limits
{

    // @limit Source size | E2-009
    // The largest program, module file or shell entry. Each file is measured on its own.
    constexpr size_t kMaxSourceBytes = 16u * 1024 * 1024;

    // @limit Nesting depth | E2-008
    // How deeply code may nest: blocks, parentheses, brackets, call arguments. The parser recurses on the native
    // stack, so this also stops hostile input from exhausting it. It is checked against the stack that is really
    // available as well, so on a very small stack it can trigger sooner.
    constexpr int kMaxParseDepth = 512;

    // @internal Parser stack per nesting level
    // Native stack the parser is assumed to need for one level of nesting.
    constexpr size_t kParseStackBytesPerLevel = 4u * 1024;

    // @internal Parser stack margin
    // Stack left untouched when the parser sizes its own budget from the stack that is really available.
    constexpr size_t kParseStackMargin = 256u * 1024;

    // @internal Parser stack budget
    // Native stack the parser may use at most: a full nesting depth plus the margin.
    constexpr size_t kParseStackBudget =
        static_cast<size_t>(kMaxParseDepth) * kParseStackBytesPerLevel + kParseStackMargin;

    // @limit Expression length | E2-008
    // How tall one expression's tree may be: the operators, indexes and slices in one chain such as `a + b + c`,
    // or the levels of nested expressions. Long chains are evaluated and freed without recursion, so this does
    // not depend on the stack; it bounds the memory and time one expression can cost.
    constexpr uint32_t kMaxExprHeight = 10000;

    // @limit Call depth | E4-017
    // How many function calls may be active at once. A call takes a frame of the bytecode machine and no native
    // stack, so this is the limit that ends runaway recursion, whatever the function's body looks like.
    constexpr int kMaxCallDepth = 1000;

    // @limit Stack budget ceiling
    // The most native stack the engine may use, however much the host offers or an embedder asks for.
    constexpr size_t kMaxStackBudget = 64u * 1024 * 1024;

    // @limit Default stack budget | E4-017
    // The engine's native stack budget when the real stack size cannot be determined (8 MiB in WebAssembly). When it
    // can, the budget is derived from it instead: everything but a safety margin, up to the ceiling above, and
    // never more than the thread really has even if a larger budget is configured. A program's own calls do not
    // draw on it. What does is work that nests inside the engine: the compiler following nested blocks, an
    // object's `to_str` run while a value is shown, a field's default value that makes another object, a module
    // that loads a module.
#if defined(__EMSCRIPTEN__)
    constexpr size_t kDefaultStackBudget = 8u * 1024 * 1024;
#else
    constexpr size_t kDefaultStackBudget = 4u * 1024 * 1024;
#endif

    // @internal Nested runs in WebAssembly | E4-017
    // How many runs of the machine may be inside one another in WebAssembly: an object's `to_str` that shows another
    // object, a default value that makes an object whose default value makes another. Natively the stack budget above
    // bounds this; WebAssembly runs on the JavaScript engine's stack, which cannot be measured, and deeper would end
    // in a JavaScript RangeError instead of E4-017.
#ifndef CUFF_WASM_NESTED_RUNS
#define CUFF_WASM_NESTED_RUNS 100
#endif
    constexpr size_t kMaxNestedRunsWasm = CUFF_WASM_NESTED_RUNS;

    // @internal Stack per nested engine call
    // Native stack one call that the engine makes from inside the machine is assumed to need at most: an object's
    // `to_str` run while a value is shown, or a default value that makes another object. Measured at about 1.1 KiB
    // and 1.6 KiB; this leaves headroom for other compilers.
    constexpr size_t kNestedCallStackBytes = 3u * 1024;

    // @limit String size | E4-026
    // The longest string a program can build.
    constexpr size_t kMaxStringBytes = 128u * 1024 * 1024;

    // @limit List and map size | E4-026
    // The most elements one list or map can hold.
    constexpr size_t kMaxCollectionItems = 32u * 1024 * 1024;

    // @limit Value nesting in output
    // How deeply nested lists and maps are written out when printed or converted to text; anything deeper is
    // shown as `[...]` or `{...}`.
    constexpr int kMaxValueDepth = 1000;

    // @limit JSON nesting | E4-025
    // How deeply nested the text `from_json` reads, or the value `to_json` writes, may be.
    constexpr int kMaxJsonDepth = 200;

    // @limit Tasks | E4-026
    // How many tasks may exist at once that have not finished: those that have not started yet, and those that wait.
    constexpr size_t kMaxTasks = 1000000;

    // @limit Waiting tasks | E4-026
    // How many tasks may be waiting at once (for another task, for `time_sleep`, for a network answer). A task that
    // has started keeps its variables until it finishes, which one that has not started does not.
    constexpr size_t kMaxWaitingTasks = 10000;

    // @limit PBKDF2 iterations | E4-025
    // The most rounds `hash_pbkdf2_sha256` may run: its iterations times the 32-byte blocks of the key it derives, so
    // the usual key of 32 bytes may have this many iterations and one of 64 bytes half as many. Ten million take some six to
    // nine seconds on a current desktop computer, and the time limit is looked at only when the call returns.
    constexpr long long kMaxPbkdf2Iterations = 10000000;

    // @limit PBKDF2 key length | E4-025
    // The longest key, in bytes, `hash_pbkdf2_sha256` may be asked to derive.
    constexpr long long kMaxPbkdf2Bytes = 1024;

    // @limit Sleep | E4-025
    // The longest `time_sleep` may be asked to wait, in seconds (1000 days).
    constexpr int kMaxSleepSeconds = 86400000;

    // How many network requests are under way at once; the ones started beyond that wait their turn.
    constexpr size_t kMaxOpenRequests = 32;

    // @limit Class inheritance depth | E4-026
    // How many parent classes one class may have in a chain (`extends` of `extends` of ...).
    constexpr int kMaxInheritanceDepth = 64;

    // @limit Members per class | E4-026
    // The most fields and methods one class can have, counting the ones it inherits. It also bounds the size of
    // every object of that class.
    constexpr size_t kMaxClassMembers = 1024;

    // @limit Classes | E4-026
    // The most classes a program can declare, modules included. The built-in `Error` class does not count.
    constexpr size_t kMaxClasses = 4096;

    // @limit Module nesting | E5-007
    // How many levels of modules may import other modules.
    constexpr int kMaxImportDepth = 64;

    // @limit HTTP connect timeout (ms) | E4-028
    // How long `DLC:network` waits to connect.
    constexpr int kHttpConnectTimeoutMs = 5000;

    // @limit HTTP total timeout (ms) | E4-028
    // How long one `DLC:network` request may take in all.
    constexpr int kHttpTotalTimeoutMs = 15000;

    // @limit HTTP response size | E4-028
    // The largest response `DLC:network` accepts, as the body and, separately, as its status line, headers and trailers.
    constexpr size_t kHttpMaxResponseBytes = 8u * 1024 * 1024;

    // @limit HTTP redirects | E4-028
    // How many redirects `DLC:network` follows.
    constexpr int kHttpMaxRedirects = 5;

    // @limit Pattern group nesting | E3-011
    // How deeply the groups of one pattern may nest.
    constexpr int kMaxRegexNesting = 64;

    // @limit Pattern size | E3-011
    // The longest pattern.
    constexpr size_t kMaxRegexPatternBytes = 64u * 1024;

    // @limit Pattern repeat count | E3-004
    // The largest count in a repeat such as `[num]100000`.
    constexpr int kMaxRegexQuantifier = 100000;

    // @internal Pattern match depth
    // How deeply one attempt to match a pattern may nest: a repeated group, such as `(ab)+`, nests once more for each
    // repeat (a repeated single character does not). Deeper is E3-103. In WebAssembly it is 240: the JavaScript
    // engine's stack, which it runs on, is far smaller than a native thread's and cannot be measured, and deeper would
    // end there in a JavaScript RangeError instead of the error.
#if defined(__EMSCRIPTEN__)
    constexpr size_t kRegexMatchDepth = 240;
#else
    constexpr size_t kRegexMatchDepth = 3000;
#endif

    // @internal Pattern cache size
    // Compiled patterns kept for reuse; the cache is emptied when it fills.
    constexpr size_t kMaxRegexCacheEntries = 512;

    // "16 MiB", "64 KiB", "500 bytes": a byte count as people write it, for messages that name a limit.
    inline std::string formatBytes(size_t n)
    {
        constexpr size_t kKiB = 1024, kMiB = 1024 * kKiB;
        if (n >= kMiB && n % kMiB == 0)
            return std::to_string(n / kMiB) + " MiB";
        if (n >= kKiB && n % kKiB == 0)
            return std::to_string(n / kKiB) + " KiB";
        return std::to_string(n) + " bytes";
    }

    // ---- how the limits depend on one another ----------------------------------------------------------------

    // The smallest stack budget the engine can end up with must still let `to_str` methods that show one another
    // nest as deep as calls may. If it could not, such a program would meet the stack budget before "maximum call
    // depth (1000)" on a platform that cannot report its stack size, and the limit the language names would not be
    // the one that applies. (Plain recursion needs no native stack, so it reaches the call depth limit anywhere.)
    static_assert(kDefaultStackBudget >= static_cast<size_t>(kMaxCallDepth) * kNestedCallStackBytes,
                  "kDefaultStackBudget cannot hold kMaxCallDepth nested engine calls: raise it, or lower kMaxCallDepth");

    // A budget that was configured or derived is clamped to the ceiling, and the default must not exceed it.
    static_assert(kDefaultStackBudget <= kMaxStackBudget, "kDefaultStackBudget exceeds kMaxStackBudget");

    // Program text is held in a string, so it can be no larger than the longest string.
    static_assert(kMaxSourceBytes <= kMaxStringBytes, "a source file could not be held in a string");

    // A pattern is a string, and the shortest pattern with a group at every nesting level is two bytes per level.
    static_assert(kMaxRegexPatternBytes <= kMaxStringBytes, "kMaxRegexPatternBytes exceeds kMaxStringBytes");
    static_assert(static_cast<size_t>(kMaxRegexNesting) * 2 <= kMaxRegexPatternBytes,
                  "a pattern at kMaxRegexNesting would not fit in kMaxRegexPatternBytes");

    // A response is read into a string.
    static_assert(kHttpMaxResponseBytes <= kMaxStringBytes, "a network response could not be held in a string");

    // Tasks are counted against the same family of limits as collections: there are never more of them than a list
    // could hold.
    static_assert(kMaxTasks <= kMaxCollectionItems, "kMaxTasks exceeds kMaxCollectionItems");
    static_assert(kMaxWaitingTasks <= kMaxTasks, "more tasks could wait than could exist");

    // Windows waits on sockets with select(), whose set holds 64 of them unless the host program raised that.
    static_assert(kMaxOpenRequests <= 64, "more requests could be open than select() can wait on");

    // A chain of parents is a chain of classes, so it can be no longer than the number of classes.
    static_assert(static_cast<size_t>(kMaxInheritanceDepth) < kMaxClasses,
                  "kMaxInheritanceDepth does not fit in kMaxClasses");

    // The connect timeout is part of the total one.
    static_assert(kHttpConnectTimeoutMs <= kHttpTotalTimeoutMs, "kHttpConnectTimeoutMs exceeds kHttpTotalTimeoutMs");

}
