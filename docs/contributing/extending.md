# Extending the Engine

This guide helps you find "which files do I touch?" when adding a feature to the
engine. Each entry is the minimal procedure, verified to actually work.

## 1. Adding a new built-in function (e.g. `print`, `math_sqrt`)

Built-ins that are always available go in `registerBuiltins()` in
`engine/interpreter/NativeFunctions.h`. Library functions that are only enabled by
`use DLC:name` go in that library's file under `engine/dlc/` (`MathDLC.h`,
`StringDLC.h`, `FilesystemDLC.h`, ...). The argument-validation helpers shared by
the libraries (`expectArgCount` and friends) and the UTF-8 text utilities live in
`engine/dlc/DLCCommon.h`. The signature is always
`Value(Arguments& args, const SourceLocation& loc)`. `Arguments` is the machine's own registers that hold the arguments, used as a vector is
(`args.size()`, `args[i]`, a loop over it).

```cpp
reg["my_func"] = [](Arguments &args, const SourceLocation &loc) -> Value
{
    expectArgCount("my_func", args, 1, loc);
    double n = expectNumber("my_func", args, 0, loc);
    return Value::makeNumber(n * 2);
};
```

A function whose first parameter is a `std::vector<Value>&` of its own is accepted as well; its arguments are moved into one.

- If it must always exist, add it to `registerBuiltins()`.
- If it is always available or belongs to the string, list, map, math or json library, and its first argument is the value it works on (`str_upper(s)`, `list_sort(xs)`), also add one row to
  `methodTable()` in `engine/dlc/MethodTable.h`: the method name (the function name without its library prefix), the function,
  the kinds of value it accepts and the library it comes from. That one row makes `s.upper()` work, produces the "undefined
  method" hint and fills the Method column of the function index. A function with no receiver (`math_min`, `random_*`) gets no row.
- Add a row to `kSignatures` in `engine/check/Signatures.h`, in the order of the names: the function, its library and the types it gives and takes. The [check before a run](../internals/check.md) and the hint
  for a function whose library is missing read it; `tests/unit/check_test.cpp` fails when the row is missing or says something else than the function does.
- For a brand-new library, create a new file in `engine/dlc/` (include only
  `DLCCommon.h`), write a `registerXxxDLC()` function, `#include` the file from
  `NativeFunctions.h`, and add one row to `dlcTable()` in that file, inside
  `#ifndef CUFF_EXCLUDE_DLC_<NAME>` like the others. The "unknown library" hint is
  generated from the table. The build files check the names given to `EXCLUDE_DLC`
  against one list, the `DLC_NAMES` line of `engine/dlc/libraries.txt`, which they all
  read (`Makefile`, `Makefile.win` and `android/jni/Android.mk` include the file;
  `android/CMakeLists.txt`, `cli/build.sh`, `cli/build.bat`, `tests/run.sh` and CI read
  the line): add the name there, in the table's order. `tools/docs.py check` fails until
  the list and the table agree, and when a build file keeps a list of its own. A command-line flag that only the
  library reads goes inside the same `#ifndef` in `engine/EngineOptionsCli.h`, and
  `tests/run.sh` (`dlc_flags`) learns it too. Make sure the name does not collide
  with an existing library.
- Name DLC functions `library_verb` (`math_sqrt`, `str_upper`, `list_sort`,
  `file_read`, ...). The name alone tells you which library a function belongs to,
  and because every library shares a single `natives_` map, it also lowers the risk
  of colliding with another library. The built-in functions have no prefix
  (`length`, `contains`, `index_of`, `task_done`): they belong to no library.
- A DLC function that touches the file system must not open paths directly; route
  them through `resolveSandboxedPath()` (`engine/dlc/FilesystemDLC.h`, which uses
  `isInsideRoot()` from `engine/common/PathSandbox.h` internally). Module loading
  and `DLC:filesystem` share the same sandbox root.
- A dangerous library that the host must be able to switch off entirely (such as
  network or file system) should get an options struct following the pattern of
  `NetworkDLCOptions`/`FilesystemDLCOptions`: add a member for it to `DLCOptions`, and
  pass the value along `Interpreter::Config` (the type `Engine::Options` is) → `DLCOptions` (filled in by `Interpreter::useStatement()`) → your
  library. The command-line flag is one entry of `engineOptionList` in `engine/EngineOptionsCli.h`: its name, its value, its
  lines in `--help` and what it does. `cuffc` and `cuffsh` both read and show their engine flags from that list, so neither
  needs to change.
- Every function you add must have a row in a table of its library's page under
  `docs/reference/dlc/` with its parameters: `python3 tools/docs.py check` fails otherwise. The function
  index and what the IDE shows of it (`ide/cuffide/functions.py`) are generated.
- `expectArgCount`/`expectArgRange`/`expectNumber`/`expectStr` validate arguments
  and produce consistent `ArgumentError`/`TypeError` messages — reuse them in new
  functions. For integer arguments use `expectWhole` (which also checks the ±2^53
  range), and for the numbers in a list `expectNumberItem`. All three refuse a number that is not finite, which a host can have put in a list.
- A function that is a formula on up to three numbers belongs in the table `formulas` of `engine/dlc/MathDLC.h`: its name, the formula, how many numbers it takes, and what is wrong when the formula gives no finite number for finite ones. The machine then works it out without
  a call ([how](../internals/bytecode.md#library-functions-of-numbers)).
- A function that can build a large string or list should check the size with
  `ensureStringSize`/`ensureItemCount` before building the result (the limits are
  in `engine/common/Limits.h`).
- A function that has to wait (for time, for a socket) must not block, or every task of the
  program waits with it. It describes the wait as a `Wait` (`engine/interpreter/Value.h`:
  `advance()` does what can be done without blocking and says whether the wait is over,
  `wakeAt()` when to try again anyway, `socket()` what to poll for reading and `wantsWrite()` whether for writing too,
  `finish()` the call's value or its error) and hands it to the machine:
  `if (WaitHook *machine = activeWaitHook()) { machine->waitFor(std::make_unique<MyWait>(...)); return Value(); }`.
  The value returned there is ignored; the call's value is what `finish()` gives. Without a
  hook (the function was called from outside a run) it does the same work blocking.
  `time_sleep` (`TimeDLC.h`) is the smallest example, and the network requests
  (`NetworkDLC.h` over `net::Request`) one that waits on a socket.
- A host program adds a function without touching the engine at all: `Engine::addFunction`
  ([C++ API](../reference/cpp-api.md#host-functions)). Add it to the engine only when every
  program should have it.

## 2. Adding a new value type

Extend the `Value` class in `engine/interpreter/Value.h`.

1. Add an entry to `ValueType` and a name to `valueTypeName()` (`Pattern` and `Object` are the most recent additions,
   and show what a reference-like type needs: its data is a struct that begins with a `Counted`, held by a `Ref`; see `engine/common/Ref.h`).
2. Add a member to the `Value::Payload` union and a case to `Value::destroy()` (a type that
   holds no pointer is listed in `isPlain()` instead), and add `make*`/`as*`/`is*` helpers. A `Value` is a tag and a payload that is
   written by hand rather than a `std::variant`, so that copying, moving and dropping one costs no call. Add the type to
   `receiverBit()` in `engine/dlc/MethodTable.h` so that methods can be called on it.
3. Add a new case to the switches in `truthy()`, `appendDisplay()` and
   `strictEquals()` (`equalsImpl`/`scalarEquals`) — the compiler catches a missing
   case via `-Wswitch`. The same goes for any other switch that branches on
   `ValueType`, such as `jsonStringifyInto()` in `engine/dlc/JsonDLC.h`.


## 3. Adding a new statement or expression

Look first for a frame that the new construct fits, and add to it:

- A construct with a body is `HEADER do: BODY end`. It parses its own header; `BodyParser::parseBlock` reads `do:` and the body, and
  `closeBlock` the `end`, with the same errors for all of them.
- A new kind of loop is a word after `loop`: a branch in `LoopParser::parse` that reads what follows the word, a `LoopKind`, and its code in the
  compiler. The body, `stop`, `skip` and the scope of the loop variable come with the frame.
- A header is made of parts that exist: `TYPE NAME` (`DeclarationParser::parseDeclaredType`), an expression (`ExpressionParser::parse`), a place
  (`PlaceParser::parse`).
- Close a bracket with `ParserCore::consumeClosing`. Line breaks inside brackets need nothing: the tokenizer gives none.

1. `engine/parser/ASTNodes.h`: define the new struct and add it to `StmtKind`/
   `ExprKind` and the matching `variant`. A statement that is larger than the others there goes in as a `unique_ptr`, as functions, classes and
   loops do (`Stmt::apart`): every statement of a program takes the room of the largest one.
2. Add the parsing logic to the appropriate parser class (`StatementParser` in `engine/parser/Parser.h`
   dispatches on a statement's first token, and `LiteralParser::parsePrimary` in `engine/parser/ExpressionParser.h`
   dispatches on an expression's first token). If you need a new reserved word or sign, add it to the list
   `CUFF_RESERVED_WORDS` or `CUFF_SIGNS` in `engine/common/Token.h`: the token, its name in `--ast` and the word the lexer
   looks for all come from there (a sign also needs its case in `Tokenizer.h`), and see section 9 for what a reserved word means for names. A new reserved word breaks every program that used it as a name, so it needs an entry in the
   changelog.
3. Add an output case to `engine/debug/ASTPrinter.h` (you can check it with `--ast`).
4. Compile it in `engine/bytecode/Compiler.h`: a statement gets a case in the scan (`scanStmt`, which collects the scopes and
   the variables a piece of code declares before any code is emitted) and in `compileStmt`; an expression gets a case in
   `genLeaf`, or in `leftOperand` (`ASTNodes.h`) and `genStep` if its first operand can be another node of the same kind, as with `a + b` or
   `x[i]`. Use the instructions that exist where they do the job. An expression that is a new operation on values usually
   needs one new instruction and nothing else.
5. For a new instruction, add a line to `CUFF_OPCODES` in `engine/bytecode/Bytecode.h` and its code to
   `Interpreter::runLoop` in `engine/interpreter/Interpreter.h`. [The bytecode machine](../internals/bytecode.md) lists the
   rules that code has to keep; check the result with `cuffc --bytecode`.
6. A statement that declares or assigns a variable has to keep what the compiler knows in step with what the machine does:
   which names are certainly declared after it, and with which type. Build with `-DCUFF_DYNAMIC_NAMES` and run the suite to
   check the route that looks names up at run time as well, and with `-DCUFF_VM_CHECK` to check what the compiler assumes about
   registers ([testing](testing.md#the-machines-other-routes)).
7. Give it a case in `engine/check/Checker.h`, so that what is inside it is checked and the names it declares are known ([how](../internals/check.md)).

If two parser classes have to call each other (for example, a new expression that
must parse sub-expressions), follow the pattern `LiteralParser` uses: keep only
a forward declaration plus the member function **declarations** in the class, and
write the actual definitions at the bottom of `ExpressionParser.h` (where
`LiteralParser::parsePrimary` is defined), after both classes are complete types.

A statement that changes a value takes a **place** as its target: an assignment, `add` and `remove` all read it with the same
function (`PlaceParser`), so a new statement of that kind needs no target rule of its own.

## 4. Adding a new kind of error

1. Add a new value to `ErrorCode` in `engine/common/ErrorCodes.h`, inside the right
   numeric band (1000=lexical, 2000=syntax, 3000/3100=regex syntax/runtime,
   4000=runtime, 5000=module, 6000=resource limit (not caught by `or_else`),
   7000=errors the program raises with `fail`, 9000=internal).
2. If needed, add a small subclass to `engine/common/CuffError.h` (skip this step if
   one of the existing classes is enough — for example, you can throw
   `CuffRuntimeError(ErrorCode::MyCode, ...)` directly).
3. The tag shown on screen (the `E4-030` form) is generated from the number (`4030`)
   by `errorCodeTag()` — do not write the tag string by hand; only write it in that
   form in a test's `.expected_code`.
4. Whether an error is `recoverable` is decided automatically by the code's numeric
   band (`errorCodeRecoverable()`) — 3100 to 5999 and 7000 to 7999 can be caught by `or_else`, the
   rest cannot. A caught error reaches the program as an `Error` object, so a new catchable code needs nothing else to be
   readable from a handler.
5. Write a one-line description after the enumerator (`Name = 4031, // What this means.`).
   The [error catalogue](../reference/errors.md) is generated from it: run
   `python3 tools/docs.py generate`. A code that nothing raises is listed as reserved
   automatically. Add a `cuff error CODE` example for it to the catalogue by hand; the documentation check runs it.
6. Add a `tests/errors/<area>/` case for the new code (the areas are listed in `tests/README.md`); `python3 tests/coverage.py` fails until the code has a test.

## 5. Adding a state to a value (e.g. belonging to a constant)

This is the pattern for changing what can be done with a value by a flag instead of a new value type. The example is `Counted::constant`, which every list, map and object in a constant has.

1. Put the flag on what the value refers to (`Counted`, which a list, a map and an object begin with), not on `Value` itself or on a wrapper. Lists, maps and objects are shared, so the flag has to live
   there to follow the value into other variables and function arguments.
2. Where the state begins, do not flag a value that something else holds too: another variable would change its behaviour without a word. **Copy it and flag the copy**, unless nothing else refers to it (`solelyHeld`).
3. Decide how deep the state goes, and keep that true everywhere. A constant is constant all the way down, so whoever checks one container never has to ask what contains it (`ConstantMarker` in `Value.h`).
4. Check the flag wherever the *content* of the value is changed: `writeField`, `writeIndex` and `applyCollectionOp` in the interpreter, the fast paths of `SetField`, `SetIndex` and `ListPush`, and the two optimisations that write in place
   ([the bytecode machine](../internals/bytecode.md#constants)). A check of the variable's own flag (the constant bit of its meta) is separate, and is what refuses `X = 2`.
5. Say what a copy does with the state. `copy` gives an ordinary value.

## 6. Toggling per-call state with function scope (e.g. `pure`)

This is the pattern for adding a modifier that is only valid "during this function
call", like `async` and `pure`.

1. Add a boolean field to `FunctionDecl` and fill it in the parser (the modifier loop
   in `FunctionParser::parse`). The new keyword also has to be accepted by
   `FunctionParser::atFunctionStart`, so that `newkeyword func ...` is recognized as a
   function declaration where `StatementParser` dispatches on the first token. A
   modifier that is written twice is a syntax error.
2. Copy the flag into the compiled function (`Proto::isPure`, set in `Compiler::compileFunction`) and from there into each
   call's frame (`Frame::isPure`, set in `Interpreter::enterCall`). A frame belongs to one call, so each call has its own
   value even under recursion, and the value is gone when the call returns; nothing has to be saved or restored.
3. Put the actual restriction or behavior at the places that check the flag. What the text of the function already
   shows is settled by the compiler: a pure method may not assign to a field, so `Compiler.h` emits the instruction that
   raises the error (`Raise`) in place of the store. What depends on the run is checked by the machine, against the frame's
   flag: `global` (`Interpreter::globalCheck`; a module's top level runs with the flag of the function that loaded it, so
   the text alone does not settle it), and a name that fails to resolve. A function scope sees only its own locals plus the
   names it bridged with `global x`, so a pure function that names a program variable fails at the lookup, and
   `Interpreter::throwUnresolved()` raises the pure-specific error when the missing name exists as a global. If your new
   restriction has a different condition, pick the points that fit it.
4. By default the flag applies **only to that function's own body** and is not
   propagated to other functions it calls (the callee has a frame of its own). For `pure` that default is too easy
   to bypass (just wrap a general function that touches globals in one more call),
   so the call itself (`Interpreter::invoke`, and `instantiate` for an `init`)
   additionally enforces "a pure function cannot call a user
   function that is not pure" — follow this pattern if you need a restriction that
   propagates through the whole call graph.

## 7. Adding a new token to regex patterns (e.g. `[newtoken]`)

1. `engine/regex/RegexParser.h`: add a new `RNodeKind` or a new character-class
   predicate if needed (the pattern tree is declared at the top of the file).
2. Add a `body == "newtoken"` branch to `parseBracket()` in
   `engine/regex/RegexParser.h`.
3. For a variable-length pattern (like email/phone/URL), add it to `PresetKind` in
   `RegexParser.h` and add the matching logic to `presetLengths()` in
   `RegexMatcher.h`, and the characters it can begin with to `presetCanBegin()` there. For a fixed-length character test, all you need is a
   `std::function<bool(unsigned char)>`, like the named classes in
   `RegexParser.h`.
4. Write a small test program, in `/tmp` or similar, that includes only
   `engine/regex/RegexEngine.h` and use it to verify the new token (this is the
   method actually used while building this repository, and it lets you check the
   regex engine quickly without the whole language pipeline).

## 8. How to verify

After adding a feature, check at least the following.

```bash
make clean && make        # -Wall -Wextra -Werror, so a warning is a failure
./cuffc --ast your_test.cuff   # inspect the parse result (AST) by eye
./cuffc your_test.cuff         # check the actual run result
bash tests/run.sh              # the full regression suite (did existing features break?)
python3 tools/docs.py check    # are the docs still true? (see "Documentation" below)
```

For a new feature, add one test alongside it to `tests/cases/<area>/` (success cases) or
`tests/errors/<area>/` (error cases) — see [Testing](testing.md). When you refactor later, that
test is your safety net as is. A feature that changes what a user can see also changes a
page under `docs/`; [Documentation](documentation.md) says which, and what is generated.

## 9. Reserved words and names (parser)

Every reserved word is always reserved: `isNameToken()` in `ParserCore.h` accepts an identifier and nothing else. When a new statement/declaration syntax has a spot where
"a name goes here", use `isNameToken(p.current())` (or `p.consumeName(...)`). A reserved word there:
a block or control-flow keyword (`end`, `do`, `if`, ...), an operator written as a word (`is`, `and`, `or`, `matches`,
`isa`) or a literal (`true`/`false`/`empty`) appearing where an expression should be usually means a real syntax error
with a missing operand, and accepting it as a name would turn a clear "unexpected token" into a misleading runtime error.

A name that a construct *declares* (a variable, a parameter, a loop variable, the name of `or_else as`) goes through `ParserCore::declareName`, which refuses a name that the function has already declared (`E2-010`). `NameScope` ends the names of a block with the block, and `FunctionNames` gives a function a list of its own, so a new construct that declares a name calls `declareName` and opens a `NameScope` for its body.

Two more rules decide what a word means from where it stands:

- **After a dot.** A member name is read by `consumeMemberName()`, which accepts any word, keywords included
  (`text.repeat(3)`, `m.end`), because a dot leaves no doubt about what the word is.
- **Type names.** The names of the types (`number`, `list`, `pattern`, ...) and of classes are not reserved. They are
  read as types only where a type may stand, which `TypeParser::atType` decides: at the start of a declaration (a type, a name and `=`), before a
  parameter name, between `func` and the name of the function, in a field declaration, in `loop repeat` and `loop each`, and after `or_else as`. Anywhere else they are ordinary identifiers.

Adding a new reserved word is a breaking change for programs that used it as a name; see section 3.

## 10. Source line and caret (`^`) in error messages

`CuffError::what()` renders only the message and the hint. The report a user sees,
with the source line and the `^`, is built by `renderErrorWithSnippet()`
(`engine/common/ErrorFormat.h`), which `Engine` calls
for you, so a front end never builds one. Code that throws a new error only has to fill
in an accurate `SourceLocation`: take it from the token that starts the construct. The
caret is automatic and is placed by display width, so it stays aligned across tabs and
Hangul.

Which text a location points into is carried by the error (`CuffError::source`); the
parser stamps every function it declares, so an error inside a module or inside a
function from an earlier shell entry is drawn from the right file. If you add something
that runs code from another source (a new kind of import, say), run its body inside the
same `attachSource` stamping that `handleError` does for a frame it leaves. [Source locations and error
reports](../internals/source-locations.md) explains all of it. If you change this
behaviour, `tests/unit/error_snippet_test.cpp` will tell you, including a check that
the reported line and column always agree with the offset.

## 11. Portability and build switches

The engine is standard C++17 with no third-party dependencies. The only code that
touches the platform is isolated: `engine/net/HttpClient.h` (POSIX sockets, or
WinSock behind `#ifdef _WIN32`), `engine/common/Attributes.h` (the stack, sleeping, waiting on sockets),
`engine/common/PathSandbox.h` (file names and links), `engine/DesktopHardware.h`, and the terminal code in `cli/` (`Platform.h`,
`Terminal.h`, `LineEditor.h`). Keep it that way: put anything platform-specific in
its own header behind a macro and let the rest of the engine see a small interface,
as `NetworkDLC.h` does with the HTTP client.

- **No sockets.** Build with `-DCUFF_DISABLE_NETWORK` to leave out the HTTP client
  and its headers (`make EXTRA_CXXFLAGS=-DCUFF_DISABLE_NETWORK`, and the same
  variable works for `make wasm` and `Makefile.win`). `use DLC:network` still loads;
  its functions fail with `DLCFeatureUnavailable` (E5-005). The
  `tests/errors/libraries/network_*.cuff` cases exercise the client itself, so they are
  expected to fail in such a build.
- **Leaving libraries out.** `-DCUFF_EXCLUDE_DLC_<NAME>` (`make EXCLUDE_DLC="..."`)
  takes a library's row out of `dlcTable()`, so nothing refers to its code and the
  linker leaves it out; its methods and its command-line flags go with it. The
  library's header is still included, so the types a host can set in
  `Engine::Options` (`Hardware`, the options of the network and the file system)
  exist in every build. Code outside a library must not call into it, or leaving
  it out would leave that code broken; see [Building](building.md#leaving-libraries-out).
- **Paths from scripts.** Wherever text written in a script becomes a file system
  path, use `pathOfUtf8()` rather than `std::filesystem::path(str)`,
  which reads the string in the ANSI code page on Windows and garbles non-ASCII
  names, and `utf8OfPath()` to turn one back into text ([code style](code-style.md#platform-code)). Paths the host hands in (`scriptDir`, `rootDir`) become paths through
  `hostPath()` in `engine/common/PathSandbox.h`: UTF-8, or ANSI on Windows when
  the string is not UTF-8.
- **Text is UTF-8** everywhere inside the engine. Convert at the edge (a console, a
  file name from the OS), not in the middle.
- **Dispatch.** The machine jumps between instructions through the addresses of labels, which GCC and Clang provide as an
  extension, and through a standard `switch` on any other compiler. `-DCUFF_VM_SWITCH` builds the `switch` form everywhere;
  run the suite on it after changing `Interpreter::runLoop`, because it is the form a third compiler would get.
- **Checking a change on other targets.** Run the suite [under the sanitizers](testing.md#sanitizers), build the `CUFF_DISABLE_NETWORK` variant if you touched
  `NetworkDLC.h`. CI also runs `tests/run.ps1` on Windows, so a change to paths or
  the CLI is checked there.

## 12. When touching function parameter syntax

The parameter list is parsed in one place, `FunctionParser::parseParam`
(`type name [= default]`). A new built-in type is added in `TypeKind` and `builtinTypeFromName`
(`ASTNodes.h`) and in `Interpreter::acceptsType`, which declarations, assignments, parameters, fields, loop variables and `or_else as`
all use (`-Wswitch` catches a missing case in the switches). Type checking happens when
the call is made, before a task is started for an async function, so a wrong call errors at the
call site — do not defer it until the task runs. Default values are worked out
at each call, in the scope of the function, after the arguments that were passed.

## 13. When touching `use` statement syntax

A DLC import is the `UseStmt::dlcs` list (name + each one's location), and a module
import is `name`/`path` (three places: `ImportParser` in `Parser.h`, `Interpreter::useStatement` and
`ASTPrinter.h`). A `use` spanning several lines is deliberately unsupported, because
the language defines a module-load command as one line (`language.md`, section 9).

## 14. Code comment policy

Comments in `engine/` record only "what the code alone cannot tell you", in a line
or two — lifetime/ordering invariants, platform quirks, stack-safety limits, and the
reason for a non-obvious check. Let names and code say "what it does", and put long
explanations in this document or in the [design notes](../internals/design-notes.md).
When you change a feature, fix the document entry that explains it as well.
