# The check before a run

Before a program runs, the engine looks it through and refuses one that has a mistake in it: a name that nothing declares, a value of the
wrong type, a call with the wrong number of arguments. The program has done nothing yet, so a typing error in its last function is found at once, and not
when that function is first called. The check is on unless it is [switched off](#switching-it-off).

```cuff error E4-020
number age = input("How old are you? ")
print(age + 1)
```

```text
ERROR: [E4-020] Check Error at line 1, column 8
  |
1 | number age = input("How old are you? ")
  |        ^^^ cannot assign a str value to number variable 'age'

  hint: a variable keeps the type it was declared with (number); use 'any' for a variable that holds different types
```

`input` always gives a `str`, so this line cannot work, whatever is typed. Written `to_number(input("How old are you? "))`, it can.

## The rule: only what is certain

The check reports code that raises an error **whenever it is run**. It never guesses, so there is nothing to argue with and no annotation to write for its sake:

- **A type that is not certain is every type.** An `any` variable, an item of a list, the entry of a map and the value of a function without a
  [return type](language.md#63-returning-values) can be anything, and nothing is said about them. `find(text, p"a")` gives a `str` or `empty`, so it may be stored in
  a `str` variable (the run finds out) and may not be stored in a `number`.
- **Values are left to the run.** A division by zero, position `9` of a list with three items and `to_number("abc")` are errors of a value, not of the program's text.
- **What an `or_else` would catch is not reported.** `print("a" + 1) or_else do: ... end` is allowed. A handler [for a class of errors](classes.md#catching-an-error) that
  does not include the error in question guards nothing.
- **Code counts even if it is never reached.** `if false do: print(nme) end` is reported when no `nme` is declared anywhere, and so is a mistake in a function that nothing calls.

The more a program says, the more can be checked: a parameter, a variable, a field and a function each may carry a type, and `any` is the way to say that everything goes.

## What it finds

An error has the code and the message that the run would have given it; the [error catalogue](errors.md) describes each code.

| Mistake | Code |
| :--- | :--- |
| A variable that is not declared, is used above its declaration, or is a global that the function has not [bridged](language.md#71-reaching-a-global-from-a-function) | `E4-001` |
| A function that does not exist, or whose library no `use` names | `E4-002` |
| A change to a constant or to what it holds, through its name or in a `with` block on it; a constant whose name is not in capitals | `E4-003`, `E4-004` |
| An operator, an index, a loop, `add`, `remove`, `fail` or a library function given a value of a type it cannot take | `E4-005` |
| The wrong number of arguments, for a function, a method, a constructor or a library function | `E4-010` |
| A value stored in a variable or a field of another type, a loop variable that cannot hold a number, a handler for a type that no error has | `E4-020` |
| An argument, or a default value, that does not fit its parameter | `E4-030` |
| A `return` that does not fit the function's return type, and a function with one that never returns a value | `E4-045` |
| A class that does not exist, in a type, after `isa` or in a call | `E4-031` |
| [Names in brackets](language.md#34-several-variables-from-one-list) for something that is no list, for a list written there with another number of items, or in a loop over a map and not two of them | `E4-005`, `E4-025` |
| A field or a method that the class does not have, is private, or is used the wrong way round | `E4-033`, `E4-034`, `E4-040` |
| `.name` or `with` on something that is no object | `E4-035` |
| `await` on something that is not a task | `E4-019` |
| `stop` and `skip` outside a loop, `return` and `global` outside a function, a function inside a function | `E4-016`, `E4-018`, `E4-021` to `E4-023` |
| A `pure` function that reaches a global, calls a function that is not `pure`, or changes a field | `E4-027`, `E4-029`, `E4-041` |
| A library that does not exist | `E5-004` |

An object is where the declared type says less than the value: a variable declared `Animal` may hold a `Dog`. A member that `Animal` does not have is therefore reported only when no class
extends `Animal`, and so are the arguments of a method that a child could have replaced. A field keeps its type in every child, so what is stored in one is always checked.

## The report

Every mistake is reported, in the order of the lines, each as a report of its own with `Check Error` in its first line; of a very long list the rest are only counted. The first report is the
one a host finds in [`Outcome::error`](cpp-api.md#cuffengine), and the others follow it in the same text.

Nothing of the program has run at that point, so no `or_else` can catch a mistake that the check found, except in a module, as below.

## Modules, shells and hosts

What is certain depends on what else can still be declared:

- **A program that loads modules** at its top level is checked when the last of them has been loaded, because only then is it known which functions and classes they brought, and what type their variables have. What stands above that `use` has run by then.
- **A module** is checked on its own when it is loaded, before its code runs. A mistake in it is an error of the `use` statement, which an `or_else` there can catch. A function or a class that a function of the
  module uses is not reported as missing, since the program or a later module may declare it. A variable is, because a module sees only its own.
- **A program one of whose functions loads a module** is checked without the names of functions and classes that nothing declares.
- **In [`cuffsh`](cuffsh.md), and for a host that [runs a program in pieces](../guide/embedding.md#one-class-engine),** every entry is checked before it runs, against what the earlier ones declared. A function may use names
  that a later entry declares, so there such names are not reported; the same goes for a file that `:load` brings in.

## Without running the program

`cuffc --check script.cuff` does the check and nothing else: the program does not run, and the exit status is 1 when something was found. It loads no modules, so in a program that uses some, a function or a class
that nothing declares is not reported, and neither is a variable that a module may lack. A file that does nothing but declare (`use`, functions, classes and variables) is taken for a module: the functions and classes that it uses without declaring them can come from the program that loads it. A variable cannot, so one that nothing declares is reported in either case. The [IDE](../guide/ide.md#the-side-bar) shows the same reports while you type, a host calls [`Engine::check`](cpp-api.md#cuffengine), and a web page
[`cuffCheck`](../../npm/README.md#api).

## Switching it off

`cuffc --no-check` and `cuffsh --no-check` run a program without the check, and a host sets [`Options::check`](../guide/embedding.md#options) to `false`. Every rule still holds: the errors are the same ones, raised when the
code runs. That is of use for a program that is meant to run into an error, such as a test of the error itself.

The check takes one walk over the program, a small part of the time that reading it takes, and changes nothing about how the program then runs.
