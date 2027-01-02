# The bytecode machine

A program is not run from its syntax tree. Each function, and each statement of the top level, is compiled into
instructions for a small register machine, and the machine runs them. This page describes what compiled code looks like,
how the compiler decides what a name stands for, and how the machine calls, loops and recovers from errors.
[How it works](how-it-works.md) says what the language rules are; this page says how the engine carries them out.

The code is in three files: `engine/bytecode/Bytecode.h` (the instruction set and what compiled code is),
`engine/bytecode/Compiler.h` (syntax tree to bytecode) and `engine/interpreter/Interpreter.h` (the machine).

## Seeing it

`cuffc --bytecode script.cuff` runs the script and prints every piece of code at the moment the compiler makes it, so
the listing and the program's own output appear in the order things happened:

```cuff
func total(list prices, number tax = 10) do:
    number sum = 0
    loop each number price in prices do:
        if price < 0 do:
            skip
        end
        sum = sum + price
    end
    return sum + sum * tax / 100
end

number shown = total([120, -5, 80])
print(f"total: {shown}")
```

```text
== statement, line 12: 5 registers ==
     0  LoadK       r1 120
     1  LoadK       r2 -5
     2  LoadK       r3 80
     3  NewList     r0 r1 3
     4  Call        r0 1  ; total
     5  ChkDecl     r0  must be number
     6  DeclG       g0 r0 [number]  takes
     7  RetNil
== function total, line 1: 8 registers, 2 parameters ==
     0  ArgJmp      1 ->3
     1  LoadK       r1 10
     2  DefChk      r1 1  must be number
     3  LoadK       r2 0
     4  EachPrep    r4 r0
     5  EachNext    r4 r3 ->10  must be number
     6  JNotLtNK    r3 0 ->8
     7  Jmp         ->9
     8  AddN        r2 r2 r3
     9  EachLoop    r4 r3 ->6  must be number
    10  Mul         r4 r2 r1
    11  DivK        r4 r4 100
    12  Add         r4 r2 r4
    13  Ret         r4
    14  RetNil
== statement, line 13: 3 registers ==
     0  Move        r1 g0
     1  ToStr       r1
     2  Concat      r0 r1
     3  Call        r0 1  ; print
     4  RetNil
total: 220
```

The function is listed after the statement that calls it, because that call is what compiled it. `r` is a register of
the running code, `g` a variable of the top level, `->` the instruction a jump goes to, a bare number or text a constant.
`engine/debug/BytecodePrinter.h` writes the listing from the same table of instructions the machine is built from.

## Pieces of code

The compiler works on one piece at a time, and a compiled piece is a `Proto`: its instructions, its constants, and the
tables the instructions refer to.

| Piece | Compiled | Kept |
| :--- | :--- | :--- |
| A function or method | The first time it is called. A function that is never called is never compiled. | For as long as the interpreter lasts. |
| A statement of the top level | Just before it runs, after every statement above it has run. | Until the statement has finished. |
| The default value of a field | The first time an object of the class is made, and only for a default that is not a literal, `[]` or `{}`. | For as long as the class lasts. |

A top-level statement is compiled late for a reason: by then the compiler can see which variables the statements before
it declared, with which types, and compile a use of one as a direct reference. A loop at the top level is one statement,
so its body is compiled once however often it runs.

## Registers and frames

A running piece of code has a **frame**: a row of **registers**. A register is a value, sixteen bytes, of which four are free:
there it keeps a **meta** word that says whether the register is a declared variable, whether it is a constant, and which
type it was declared with. A row of registers is therefore also a row of values, which is how a library function receives
its arguments. The compiler gives a frame its registers in this order:

```text
 r0                                                        r(n-1)
 | self | parameters | variables | block variables | global flags | temporaries |
   ^ methods only      ^ of the function's own scope  ^ one for each `global name`
                                   ^ of `with` bodies and `or_else` handlers
```

Every variable a function declares has its own register for the whole call, so reading or assigning a variable is a
move between registers and involves no table. Temporaries hold the operands of an expression that is being worked out,
the arguments of a call that is being prepared, and a loop's own bookkeeping.

Registers live in blocks that never move (`Segment`), each twice the size of the one before, and frames in blocks of `Frame`
records that never move either (32 to a block for the program, 4 for a task), so a pointer to a register or to a frame stays
valid while other code runs. A program's variables of the top
level are not registers: they live in a `VarTable`, one slot for each name, in chunks that never move. A function refers to a
slot by its address, through instructions of their own (`GetG`, `SetG`). A statement of the top level runs once, right after it is
compiled, so where its frame will be is known, and with it how far each slot is from the frame. An operand is such a
distance, so the statement's instructions take the program's variables as they take registers, and a loop at the top level costs
what the same loop costs in a function. The listing shows such an operand as `g` and the number of the variable. A call can assign to a
variable of the top level, which it cannot to a register: an expression that has read one, and then calls something, copies it first
(`Compiler::settle`).

## Instructions

An instruction is the address of the machine code that carries it out, an operation, sixteen bits of flags `x`, and three
operands `a`, `b`, `c`.

```cpp
struct Instr { const void *code; uint16_t op; uint16_t x; int32_t a, b, c; };
```

The machine goes from one instruction to the next with one jump through `code`; everything else reads `op`.

A register operand is the register's offset in bytes from the start of the frame, and a constant operand its offset in
the constant table, so the machine reaches either with one addition. A jump operand counts instructions from the one
after the jump. The instruction set is one table, `CUFF_OPCODES` in `Bytecode.h`, which names each instruction and what
its three operands are; the table of the machine's addresses, the printer and the count of instructions are all made from it.

The syntax tree node an instruction came from is kept in a list beside the instructions (`Proto::nodes`). The machine
looks at it only when an instruction fails, to find the position for the error report, and for the few instructions
whose work is described by the node itself.

### Values and variables

| Instruction | Does |
| :--- | :--- |
| `LoadK r k`, `LoadNil r`, `LoadBool r` | Puts a constant, `empty`, or `true`/`false` in a register. |
| `Move r r`, `Take r r` | Copies a register, or moves it and leaves the source empty. `MoveN` is `Move` between two registers that hold nothing counted (see [Numbers](#numbers)). |
| `GetG r g`, `GetGC r g` | Reads a variable of the top level; `GetGC` first checks that it has been declared. |
| `SetG g r`, `SetGU g r` | Assigns to one; `SetG` checks the value against the declared type, `SetGU` is used when the compiler has already proved the type. |
| `CheckG g` | The checks an assignment makes before its right-hand side is worked out: the variable exists and is not a constant. |
| `DeclG g r m`, `Decl r r m` | Declares a variable of the top level, or one in a register, with the meta `m`. |
| `ChkDecl r r`, `ChkLoop r` | Checks a value against the type of the declaration or loop variable it is about to be stored in. `ChkDecl` moves it there as well when nothing else has to be done with it. |
| `Unpack r r i` | `[TYPE NAME, ...] = list`: the `i` items of the list in the second register go into the registers from the first on, where each is then declared like any other value. A list with another number of items is refused. In a `loop each` over a map it gives the key and the value of the pass (*in parts* in a listing). |
| `Store r r t` | Assigns to a variable in a register, checking the type `t` when the compiler could not prove it. |
| `GetName r n` | Finds a variable by name at run time (see [Names](#names)). |
| `GetModule r n` | Finds `module.name` at run time, where the compiler could not settle what it stands for (see [Modules](#modules)). |
| `SetMeta r m`, `Undecl r i`, `Freeze r` | Marks a register as a declared variable; marks a block's registers as not declared when the block is entered; makes a value part of a constant, with all that is in it (see [Constants](#constants)). |
| `PlaceholdG g m`, `PlaceholdL r m` | After a declaration failed, before its `or_else` runs: declares the name `empty`, whatever it held. |
| `BindG g r m`, `BindL r r m`, `Bridge r` | Gives a loop variable its value; records that `global name` has run in this call. |

### Operators and jumps

| Instruction | Does |
| :--- | :--- |
| `Add` `Sub` `Mul` `Div` `Mod` `Pow` | `a = b op c` on registers. Two numbers are handled in place; anything else (text joined with `+`, a type error) goes to the general routine. A flag on `Add` says that the left operand is a temporary, whose text or list may be added to where it is: when nothing else holds it, or only the global, field or item that the instruction after the `Add` overwrites with the result (`placeOverwritten`). |
| `JoinPart r r r`, `JoinEnd r r r` | `x = x + a + b`, unless the compiler knows that it is about numbers. `JoinPart` checks a part against `x` and adds it to the parts already in register `a`; `JoinEnd` adds them all to `x`, where it is if `Add` might. For an `x` that is short, or neither a text nor a list, they add in turn as `Add` does. Lists wait only when no later part can run code, which could change them. |
| `AddK` ... `PowK` | The same with a number constant on the right, as in `n - 1`. `AddK` and `MulK` also do `1 + n` and `2 * n`: a flag says that the constant stands on the left, for the messages. |
| `KSub`, `KDiv` | `1 - n` and `1 / n`: a number constant on the left. |
| `AddN` ... `ModN`, `AddNK` ... `ModNK`, `KSubN`, `KDivN` | The same for operands that can only be numbers (see [Numbers](#numbers)). |
| `Neg` `Not` `ToBool` | `-x`, `!x`, and the truth of a value as a boolean. |
| `Lt` `Le` `Gt` `Ge` `Eq` `Ne` `Matches` `Isa` | Comparisons that leave a boolean in a register. |
| `Jmp`, `JmpIf r` | Jumps always, or on the truth of a register. |
| `JLt` `JLe` `JGt` `JGe` `JEq`, and the same with `K` | Compare and jump in one instruction: the condition of an `if` or `loop while` needs no boolean in between. `JEqK` takes any literal, the others a number. |
| `JNotIf`, `JNotLt` ... `JNotEqK` | The same, jumping when the test does not hold. `is not` is `JNotEq`. |
| `JLtN` ... `JNotEqNK` | The comparisons for operands that can only be numbers. |
| `JAnd`, `JOr` | The short circuit of `and` and `or` when the result is wanted as a value. |

A jump that goes back to the start of a loop carries a flag that counts one pass against the step budget.

### Lists, maps, text, objects

| Instruction | Does |
| :--- | :--- |
| `NewList r r i`, `ListAdd r r` | Makes a list from consecutive registers; a long literal is built by adding to it instead. |
| `NewMap r i`, `MapSet r r r`, `ChkKey r` | Makes a map and fills it; checks that a key is a str. |
| `Index r r r`, `IndexK r r k`, `Slice r r r` | `x[i]`, the same with a literal, and `x[a ~ b]`. |
| `Index2 r r r r` | `rows[i][j]` where `j` is a variable: both steps, without a copy of the row in between. |
| `ToStr r`, `Concat r r` | An f-string: each embedded value becomes its text, then the pieces are joined once. When the first piece is a text that `Add` might add to where it is (`t = f"{t}..."`), `Concat` adds the others to it. |
| `GetField r r c`, `SetField r r c` | Reads or assigns a field. `c` is an inline cache (see [Caches](#caches)). |
| `With r r` | Checks that the value of `with` is an object and keeps it for the block. |
| `PlaceChk o`, `PlaceSet r r o`, `CollOp r r o` | The general form of an assignment, and of `add`/`remove`, to a place such as `a.items[2].name`: the checks made before the value is worked out, then the walk down the place and the store. A walk over items that are there and fields met before copies nothing on the way (`followPlace`). |
| `ListPush r r`, `SetIndex r r r` | The short forms for `add x to xs` and `xs[i] = x` when `xs` is a variable in a register. |

### Calls, loops, statements

| Instruction | Does |
| :--- | :--- |
| `Call r i f` | Calls by name: a user function, else a class (which makes an object), else a native function. The arguments are the `i` registers from `r`, and the result replaces the first of them. |
| `CallF`, `CallC`, `CallN` | What a `Call` turns into once it has run: a call that goes straight to the function, the class or the library function it found (see [Calls that have settled](#calls-that-have-settled)). A listing, made before the code runs, shows none. |
| `CallM r i c`, `CallS r i`, `CallW r i i` | A method call on the object in `r`, a `super` call, and a call by name inside `with`, where the name may be a method of the object. |
| `AwaitF`, `AwaitM r`, `AwaitS` | What `await` of a call checks before the arguments are worked out: that the function is `async`. |
| `Await r` | `await` of any other value: the value in `r` must be a `Task`. Its result replaces it, at once when the task has finished, or when the running task, which waits for it, is taken up again. |
| `Ret r`, `RetNil` | Returns a value, or `empty`. |
| `ChkRet r` | Checks what is about to be returned against the function's return type, when the compiler could not prove it. |
| `ArgJmp i j`, `DefChk r i m` | The start of a function with default values: skips the code of a default whose argument was given; checks a default's value against the parameter's type. |
| `ForPrep r r j`, `ForNext r r j` | `loop repeat`: works out both ends and the step once, and jumps past the loop when a step leaves nothing to count; then steps. |
| `EachPrep r r`, `EachNext r r j`, `EachLoop r r j` | `loop each`: takes what the loop walks, then hands out one element each pass. `EachNext` stands before the body and jumps past it when there is none; `EachLoop` stands after it and jumps back while there is one. With names in brackets (*in parts*) `EachPrep` takes the values of a map too, and an `Unpack` begins the body. |
| `GlobalChk`, `DefFunc`, `Use`, `Fail r`, `RetChk`, `ErrChk r`, `Raise` | `global` outside a function, a nested `func`, `use`, `fail`, `return value` outside a function, a class after `or_else as` that does not exist, and an error the compiler could already see. |

## Names

What a name stands for is the compiler's main decision, and it makes it once, when the code is compiled. For every use
of a name it knows the function's whole text: which scopes there are, which variables each declares and where, and where
`global` is written. It also follows, statement by statement, which variables are **certainly declared** at
the point it has reached: a declaration counts from the next statement on, a declaration inside an `if` counts inside
that branch but not after it, and what was certain before a loop is what is certain after it.

- **A variable that is certainly declared** is used through its register directly. This is the common case, and it is
  why a loop body costs one instruction for each operation in it.
- **A variable that might not be declared yet**, such as one that an earlier `if` declares, or that has two declarations
  with different types in two blocks, is found at run time by `GetName` or by the general place instructions. The
  compiler has already worked out the chain of places to try, in the language's order: the innermost scope outward,
  the fields of a `with` object where the block has one, then a top-level variable that `global` has linked. The
  machine walks that chain and asks each register's meta whether it is declared. The error for a name that is found
  nowhere is raised by the same walk.
- **A variable of the top level**, read by a top-level statement or by a function after `global name`, is used through
  the address of its slot.

Meta is only kept up to date for the variables that some instruction will ask about. The compiler finds out which those
are while it compiles: it begins by assuming none, and when a use turns out to need a variable's meta it starts the piece
again with that known. Ordinary functions never need a second pass.

The compiler also follows types. When it can prove that a value has the declared type (a number literal, the result of
arithmetic on two `number` variables, a variable assigned to another of the same type), it leaves the check out and lets
the instruction write its result straight into the variable's register. When it cannot, the store carries the type and
the machine checks it. Either way a variable never holds a value of another type than its own.

### Numbers

When a piece of code is finished, the compiler goes over it once more (`Compiler::RegisterKinds`). For each register it collects what any
instruction of the code can put there, without regard to the order they run in: a number, some value that needs no counting (a
number, a boolean, `empty`), or anything. A variable declared `number` holds a number whatever is assigned to it, the result of
`-` is a number or the instruction fails, and the result of a call can be anything. An instruction whose operands can only be numbers, and whose
result does not replace something counted, becomes its `N` form, which reads, calculates and writes without asking. Whether the result is finite is
asked in either form.

The same pass finds the registers that can hold something counted at all. Only those are looked at when a call returns. This
relies on a call beginning with none in its registers, except for the arguments. An expression can leave one behind in the
temporaries above, which are the callee's registers from then on, so a call instruction that this can happen to carries a flag and lets them go first.

Code that runs once, a statement without a loop, is left as it is.

### Modules

Every module has a `VarTable` of its own, and code knows the table of its text (`Proto::home`): `global name` is a slot of that table, so a function of a module needs nothing at run time to reach the right variable.

`module.name` is known to the parser, which looks for the `use` statements of a text before it reads the rest: it marks the name of the module (`IdentifierExpr::isModule`), so the two words are not taken for a field of a variable (`moduleOf`). Which module that is, is known when the `use` has run
(`VarTable::modules`).

Once a module has run to its end its top level declares nothing more, so its variables have their final types and places. From then on `module.name` is compiled as a variable of the code's own top level is: an operand in a statement of the top level, a `GetG` in a function. `GetModule` is left for the cases
where that could change: the module is still running or not loaded, the text has a `use` of the name with another path, or the code is in a `with` block, where a member of the object comes first. Functions of pure code get it too, since it raises their error.

### Functions that use the program's variables

A function is compiled once, but the variable that `global count` links to may be declared again with another type
later, in a block beside the one that declared it (a name a block declares is forgotten when the block
ends). So when a function is compiled against a top-level variable, the
variable's slot is marked as watched, and declaring it differently marks every such function's code as out of date. The
next call compiles the function again. If the function is running at that moment its old code is kept until it returns.

## Calls

A call puts its arguments in consecutive registers and names the first. For a user function, the machine makes a new
frame **on top of those registers**: the callee's first parameter is the register the caller put the first argument in.
Nothing is copied, and when the callee returns, its result is in the register the caller named. A method call has the
object in the register before the arguments, where the callee finds it as `self`.

The call itself checks, in order: that a `pure` function is not calling one that is not, the types of the arguments
against the parameters, the number of arguments, the call depth, and the step budget. The budget and the deadline of `--timeout` are one count:
with a deadline, the steps are taken from the budget a few at a time, and the clock is looked at in between. A parameter that was given no argument gets its default from the first instructions of the
function itself, which is why a default is worked out anew in every call, after the parameters before it are bound.

A library function gets the registers themselves (`Arguments`), and what is left in them is let go when it returns.

### Calls that have settled

Most of what a call checks has the same answer every time the instruction runs: which function has the name, whether a pure
function may call it, how many arguments there are. The first `Call` that gets through them turns its instruction into the
one for what it found: `CallF` for a function, `CallC` for a class, `CallN` for a library function. The types of the arguments are
looked at by these only where the compiler could not tell them (`Proto::provenArgs`).

What was settled can change in two ways, and both are noticed by the instruction. A `func` inside a block of the top level can declare a name again as another
function (`UserFn::settled` is then empty for good), and a program can give a name of a library function to a function or a class of its own
(`nameTaken`). The instruction then becomes a `Call` again.

### The native stack

A function call does not use the native stack. The machine is one C++ function with a loop (`Interpreter::runLoop`);
calling makes the callee's frame the current one and continues the loop, and returning goes back to the caller's frame.
How deep a program may recurse is therefore a count of frames ([limits](../reference/limits.md)), and does not depend on
what the function's body looks like.

The loop is entered again from inside itself in three cases, each of which is the engine calling back into a program
while it is in the middle of something: an object's `to_str` run because a value is being shown, the default value of a
field while an object is made, and the top level of a module. These do use native stack, and the stack budget is what
bounds them ([resource limits](resource-limits.md)).

A task is not one of them. Each task has a stack of its own, frames and registers as the program's has, and switching to
it swaps which stack the loop works on: the loop returns, leaving the frames where they are, and is entered again on the
other stack. A task's stack starts small (four frames and 32 registers) and grows as the program's does. When a task has to
wait inside one of the three cases above, C++ is still on the native stack and the loop cannot return; the machine then
runs the other tasks from where it is until the wait is over ([tasks](how-it-works.md#tasks)).

## Loops

`loop repeat` keeps three hidden registers: the current number, the last one, and the step. `ForPrep` fills them
from the two ends and what follows `by`, with 1 or -1 as the step when there is none. The last number is the last one that the steps reach, so `ForNext` has to compare for equality only; it steps, writes the loop variable and jumps back. `loop each` keeps what it walks (the
list's items, the map's keys or the text) in hidden registers too, taken once by `EachPrep`, which is why changing the
list inside the loop does not change what the loop visits. For a map of more than a few keys that is a `KeyWalk`, which reads the keys from the map until they are about to change. A loop variable of the top level is declared by `BindG` on the first pass, and written
by the loop instruction on the others, unless the statement declares the name as something else too.

With names in brackets the loop has a fourth hidden register. For a map it holds a list of the values, which are taken at the start as the keys are, and `Unpack` reads the one that belongs to the pass; the key comes from `EachNext` as ever.

`loop while` is compiled with its condition at the bottom, so one pass is the body and one compare-and-jump. `stop` and
`skip` are jumps; the compiler knows the loop they belong to, and one that is in no loop compiles to the instruction that
raises the error.

## Constants

The compiler refuses what is written through a constant's own name. Everything else is up to the value: a list, a map and an object each carry a mark (`Counted::constant`), and every instruction that changes one looks at it first, on
its fast path too. `Freeze` sets the marks when a constant is declared, and `Interpreter::finishObject` does the same for the constant fields of an object when its `init` returns.

What lies inside something marked is always marked itself, so one look is enough at any depth. `ConstantMarker` (`Value.h`) keeps that true. It goes through the value with a list of its own instead of recursion. What only the value itself holds is marked in place, which costs nothing for a list written in
the declaration; what something else holds too is copied first, once for each such thing, so that nobody else sees the change and shared parts stay shared. `copy` takes the same way backwards.

Two optimisations write to a value without going through such an instruction, and have to ask as well: `x = x + more`, which adds to the old value where it is (`placeOverwritten`), and a walk down a place that stores at its end (`replaceableAt`).

## Library functions of numbers

A function such as `math_floor` or `math_clamp` is a formula on up to three numbers, and calling it the general way costs many times more than working it out. So it is registered with that formula beside it (`NativeFn::ofNumbers`). `CallN`, and a method call on a number, use the formula when
every argument is a number and there are as many as it takes. A formula that has no value for its arguments gives NaN; the function itself is then called and raises the error. It is also called when an argument is not finite, which only a host can bring about, since a formula such as the one of
`math_sign` would have an answer even then.

## Errors and `or_else`

An error is a C++ exception thrown from inside an instruction. The loop catches it and looks at the current frame's
**handler table**: for each `or_else` in the piece of code, the range of instructions it guards, where its handler
begins, the register for the `Error` object and the type it is declared with. If the failing instruction is inside a range and the error is of that type, the frame continues at
the handler. If not, the frame is left (its registers are released) and the caller's table is asked, and so on down to
the frame the loop was entered for; from there the exception goes on to whoever entered the loop.

Leaving a frame, or catching in it, stamps the error with the source text of that frame's code. An error raised in a
function from another file, or from an earlier entry in the shell, is therefore reported against the text it was written
in, whatever it was doing when it failed.

`stop`, `skip` and `return` in the wrong place are errors that the `or_else` of the same piece of code must not catch
(the statement they would leave is the one being guarded). The machine notes the frame such an error came from and skips
that frame's handlers.

## Caches

Some instructions remember what they found last time, in a slot of their own beside the code:

- `GetField` and `SetField` remember the class of the object, the position of the field and, for a write, its type. They do so only when
  the code may do to that field what it does: a private field read from outside, or a constant one written, is never remembered.
  One comparison then settles the lookup and the permission.
- `CallM` remembers the class and the method it resolved to, with the method's compiled code, when a call like it is settled in
  the sense above. For a value that is no object it remembers the kind of value and the library function.
- A step of a place that names a field (`PlaceStep::known`) remembers what `SetField` does.
- A call or a name inside `with` remembers whether the name was a member of the object's class.

A class is declared once in an interpreter and lives as long as it, so its address stands for it. An object that a host brings
from another engine is of a class that may go away, and is never remembered (`isOwnClass`).

## Rules for changing the machine

- An instruction is added in three places: a line in `CUFF_OPCODES` with its operands, the code that emits it in
  `Compiler.h`, and a `CUFF_VM_CASE` block in `runLoop`. The printer and this page's listing follow from the table. Add
  the instruction to the table above.
- The loop jumps from one instruction to the next through the address in the instruction on GCC and Clang, and through a `switch`
  elsewhere or with `-DCUFF_VM_SWITCH`. That jump runs no destructors, so no `Value`, `Ref` or
  string may be in scope where `CUFF_VM_NEXT()` is written; such a local goes in an inner block that ends first. Clang
  refuses code that breaks this rule.
- The `catch` blocks of the loop read none of the loop's local variables. The frame's position is written to the frame before anything that can
  fail, run other code or set the task aside (`CUFF_SAVE`), and the current frame is a member. This is what lets the compiler keep the instruction pointer
  and the frame's base in machine registers. `CUFF_VM_CASE` begins an instruction with that write; `CUFF_VM_FAST` leaves it to
  the instruction, which makes it on every way but its fast path.
- `-DCUFF_VM_CHECK` makes a build that finds mistakes of this kind: it forgets the position at every instruction, and it stops when a call begins
  with, or leaves behind, a counted value where `RegisterKinds` says there is none. It also holds the [check before a run](check.md#keeping-it-honest) to its word, which goes by the syntax tree node of an instruction. An instruction that writes to a register
  has to be named in `RegisterKinds::follow`, and the whole suite must pass on this build.
- A function called from the loop takes at most six arguments, counting `this` and a returned structure. One more is
  passed on the stack, and GCC on Linux then gives the whole loop a frame pointer, which costs it a register.
- Whatever a slow path needs (the node, the position, the call's name) is worked out in the slow path. The fast path of
  an instruction should touch its operands and nothing else.
- Code that allocates (making a map, a list of many values) is a candidate for a function of its own, out of the loop.
  How GCC shares the registers among the loop's values depends on everything inlined into it, also into instructions
  that a benchmark never runs: in 6.0.0 an inlined `make_shared<ValueMap>` put `fr` on the stack, and every instruction
  paid a load for it (3% more instructions for calls). After a change to the loop or to what it inlines, count the
  instructions of the call and loop benchmarks with Callgrind, which does not vary between runs, and compare.
- A change to what the compiler proves is checked against a build that proves nothing: `-DCUFF_DYNAMIC_NAMES` looks
  every name up at run time, and the whole suite must pass on it ([testing](../contributing/testing.md)).
