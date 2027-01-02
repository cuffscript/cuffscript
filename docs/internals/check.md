# The check before a run, from the inside

[The check before a run](../reference/check.md) says what is reported. This page says how `engine/check/Checker.h` finds it, and what to keep in mind when changing it.

## Where it sits

```text
parseProgram -> Interpreter::execProgram
                  declare()   functions and classes go into their tables
                    check()   <- here, when the program loads no modules
                  statement 1 ... the last `use name from`
                    check()   <- or here
                  the statements after it
```

The check runs once the functions and classes are in the interpreter's own tables, so it asks those and keeps none of its own. When it finds something in a text that has just been
declared, `declare` takes the declarations back, as it does when a class is wrong: the corrected text can be run in the same engine.

The parser notes what the check would otherwise have to look for in the whole tree: the last statement that loads a module, whether a function loads one, the libraries that are named
and the functions that a block declares (`Program`).

## What is known about a value

`Checker::Type` is a set of the nine kinds of value, one bit for each (`Kinds`), and for an object the class it is of, or of which it is a child. "Not known" is the set of them all. A mistake is an empty
intersection: `+` asks for a number, a `str` or a list on both sides, and `{str, empty} + {number}` leaves nothing. So there is no special case for `any`, for what a failed declaration
leaves (the declared type, and `empty`), or for a name with two declarations (the union of both).

A class says "or a child of it", unless the object was made by calling the class on the spot. A child cannot redeclare a field, so the type of a field holds for all of them; it can replace a method and add members, so a
missing member or a wrong call is reported only when no class extends the one in question (`ClassInfo::isExtended`).

`Signatures.h` is the same for the library functions: a word of letters for the result and one for each parameter. A function without a row is not checked.

## What is known about a name

A function is walked in the order of its text, with the names of each scope collected before its statements, as the [compiler](bytecode.md#names) does. A name is reported when

- nothing in the function declares it, or its declaration comes later and no loop around could have run that first;
- no `with` block is in between, since the object may have a member of that name;
- it has certainly been declared where it is used, if a handler or a `with` block declares it. Those have names of their own, so before the declaration, or behind a branch or a loop that may not have run, the same name can stand for a variable outside.
  `Var::sure` says so: a declaration sets it, and the end of the branch or the loop around it takes it back;
- and nothing that comes later can declare it: another text of the engine, a host, and for a function or a class also a module.

A variable of the top level never comes from a module, so those are known even when modules are missing, and in a file that only declares (`varsKnown_`). `module.name` is looked at when the module has run to its end (`VarTable::complete`).

That nothing comes later is why `run` has `last`, why a program with modules is checked after the last `use`, and why a text that is only checked and does nothing but declare is taken for a module (`Interpreter::checkOnly`). `global x` makes a variable of the function out of one of the top level, with the type that all declarations there have in common.

## Reports

The checker writes no messages of its own where the run has one. It makes a value of the type in question and calls the function of the interpreter that throws the error (`report` catches it), so the two cannot drift apart. The error
gets the category `Check Error`; the first one is thrown with the reports of the others in `CuffError::more`.

What is inside an `or_else` that takes every error is walked with the reports off (`guards_`), because it still declares names.

## Keeping it honest

A report about code that works is the one mistake the check must not make. Four things look for it:

- **The checking build** (`-DCUFF_VM_CHECK`). Without the check (`--no-check`), it looks the program through all the same and notes, by syntax tree node, what it would have reported. When the machine carries out an instruction of
  such a node, that is an internal error (`Interpreter::refusedWorks`). Every program that the suite or [`fuzz.py`](../contributing/testing.md#the-machines-other-routes) runs on that build is a test of the check.
- **[`check_fuzz.py`](../contributing/testing.md#the-check-against-runs)** makes programs that reach every statement, and wants each one that is refused to fail when it runs.
- **[`reference_fuzz.py`](../contributing/testing.md#programs-against-a-second-interpreter)** on the checking build: its programs declare one name in several scopes, and most of their statements stand in a handler, a branch or a loop.
- **`tests/unit/check_test.cpp`** calls every library function with every kind of value and every number of arguments, and compares what it takes and gives with its row in `Signatures.h`.

A new statement or expression needs its case in `statement`, `leaf` or `step`, and in `collect` when it declares a name. When in doubt, return `Type()`, which is every type: nothing is reported about it.
