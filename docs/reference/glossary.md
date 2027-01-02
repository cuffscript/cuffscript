# Glossary

The words this documentation uses in a particular way, in alphabetical order. Each entry points to the page that defines the thing fully.

**any.** The type of a variable, parameter, field or loop variable that accepts a value of every type, `empty` included. See [variables](language.md#31-declaring-a-variable).

**AST (abstract syntax tree).** The tree the parser builds from the tokens of a program, and that the engine compiles to [bytecode](../internals/bytecode.md). `cuffc --ast` prints it. See [Architecture](../internals/architecture.md).

**async function.** A function declared `async func`. Calling it without `await` starts a task (see **task**) and gives a `Task` at once; `await f()` runs it on the spot. See [tasks](language.md#65-asynchronous-functions-and-tasks).

**await.** Before a call of an `async` function, runs it right where it is written. Before a `Task`, waits until that task has finished and gives its result, or raises its error. Using it on a function that is not `async`, or on a value that is not a task, is `E4-019`.

**bridge.** `global name` inside a function: it makes the global variable `name` visible there. Without it a function sees only its own variables. A constant needs the same bridge to be read. See [scope](language.md#7-scope).

**budget.** A limit a host puts on a run: `--max-steps` and `--timeout`. A run that exhausts it stops with `E6-001` or `E6-002`, which cannot be caught. Budgets are off unless set. See [`cuffc`](cuffc.md#options).

**builtin.** A function that is always available without `use`, such as `print`, `length`, `to_number` and the text functions `find` and `replace`. See [built-in functions](builtins.md).

**capture.** The part of a text that a group in a pattern matched, kept by `match`. Numbered captures come from `( )` and are counted from 1; named captures come from `<name:...>`. See [pattern syntax](patterns.md#22-extracting-1-based-indexed-captures-match).

**catchable (recoverable).** An error that `or_else` can handle. Run-time errors (`E4-`), module errors (`E5-`), the errors a pattern raises while matching (`E3-1`) and the errors a program raises with `fail` (`E7-`) are catchable; syntax errors, pattern syntax errors and budget errors are not. See the [error catalogue](errors.md).

**check.** The look through a program before it runs, which refuses one with a mistake that is certain; also `cuffc --check`, which does that and does not run it. See [the check before a run](check.md).

**child class.** A class declared `class Child extends Parent`. It has every field and method of its parent, and may replace methods. Its parent is also called its *superclass*; the child is a *subclass*. See [inheritance](classes.md#inheritance).

**class.** A description of a kind of thing: the fields its objects hold and the methods they have. Declared with `class Name do: ... end` at the top level of a file; its name starts with a capital letter. It is also a type name. See [classes](classes.md).

**constant.** A variable declared `constant`, whose name is written in capitals and which cannot be changed. A field can be a constant too. What a constant holds is read-only as a whole, at any depth and under every name. See [the language reference](language.md#33-constants).

**cycle.** Lists, maps or objects that refer to each other in a ring, such as a list that contains itself. Counting alone cannot free one, so the engine looks for them from time to time and frees those nothing else refers to. See [memory](../internals/how-it-works.md#memory).

**display form.** How a value is turned into text by `print`, `to_str` and f-strings. See [types and values](language.md#2-types-and-values).

**DLC library.** One of the libraries a program loads with `use DLC:name`, such as `math`, `string` or `json`. See [libraries](dlc/README.md).

**embedding (host).** Using the engine from another program. The program that does so is the host; it decides the options, the budgets and what happens to output. See [Embedding the engine](../guide/embedding.md).

**empty.** The value that means nothing: the result of a failed `find`, of a function that returns nothing, and `null` in JSON. It is also a type name, and falsy.

**engine.** The C++ headers under `engine/` that tokenize, parse and run CuffScript. `cuffc`, `cuffsh` and the WebAssembly package are front ends to it.

**Error.** The built-in class that describes what went wrong, with the fields `message`, `code`, `line`, `column`, `hint` and `backtrace`. A handler written `or_else as Error err` receives one; `fail` raises one; a class of your own may extend it. See [errors are objects](classes.md#errors-are-objects).

**f-string.** A string written `f"..."` in which `{expression}` is replaced by the display form of the expression's value. `{{` and `}}` are literal braces.

**fail.** The statement that raises an error from the program: `fail "message"` or `fail Error("message")`. See [errors are objects](classes.md#errors-are-objects).

**falsy / truthy.** Every value can be used as a condition. `false`, `0`, `empty`, the empty string, the empty list and the empty map are falsy; everything else is truthy, including the string `"0"`.

**field.** A value that belongs to an object, declared in its class like a variable and reached with a dot: `player.score`, or `self.score` inside a method. See [fields](classes.md#fields).

**flag.** A letter after a pattern literal: `i` ignores case, `m` makes `[start]` and `[end]` work on each line. See [pattern syntax](patterns.md#28-the-flags-system).

**function scope / block scope.** A function has a scope of its own that cannot see its caller's variables; the body of an `if` or a loop does not open a scope, so what it declares stays visible after it. See [scope](language.md#7-scope).

**handler.** The block after `or_else`, which runs when the statement before it fails.

**hoisting.** Functions and classes are known to the whole program before it starts, so one can be used above the place where it is declared. Two functions of one name in one file are `E2-010`.

**init.** The method of a class that runs when an object is made and receives the arguments of the call: `Player("Ann")` runs `Player`'s `init` with `"Ann"`. See [making an object](classes.md#making-an-object).

**interpolation.** See f-string.

**isa.** The comparison that tells whether an object belongs to a class or to one of its children: `pet isa Animal`.

**list.** An ordered collection of values, written `[1, "a"]`, indexed from 1. Lists are shared, not copied, when assigned.

**literal.** A value written directly in the program: `42`, `"text"`, `true`, `[1, 2]`.

**map.** A collection of string keys and values that remembers the order the keys were added, written `{"a": 1}`.

**match (value).** The result of the `match` function: the first place a pattern matched, with its captures. It prints as `<match "text">`. Declared with type `match`.

**method.** A function that belongs to a class and works on one object, called with a dot: `player.sayhello()`. Built-in values have methods too: `"abc".upper()`. See [methods](classes.md#methods) and [method calls](language.md#104-method-calls-on-built-in-values).

**module.** A `.cuff` file loaded with `use name from folder`. Its variables are its own; the file that loads it reads them as `name.variable`. See [Modules](../guide/modules.md).

**native function.** A function implemented in C++ rather than in CuffScript: the builtins and the library functions.

**object.** One thing made from a class: it has its own values for the fields of the class and the methods of the class. Objects are shared, not copied, when assigned. `object` is also the type that accepts any object. See [classes](classes.md).

**or_else.** Attaches a handler to a statement or a block that may fail. See [errors](language.md#8-errors-and-or_else).

**pattern.** A description of text by shape, such as `[up]2-[num]4`. A pattern literal is written `p"[up]2-[num]4"` and has the type `pattern`; `matches` and the text functions use it. See [pattern syntax](patterns.md).

**names in brackets.** `[number a, str b] = list`: a declaration for each item of a list, also in a `loop each`. See [several variables from one list](language.md#34-several-variables-from-one-list).

**place.** A spot that holds a value and that an assignment, `add` and `remove` can work on: a variable, a list item, a map entry or a field, such as `x`, `grid[2][3]` or `self.items`. See [places](language.md#51-places-assignment-add-remove).

**position.** A place in a list or string. Positions start at 1, and a negative position counts from the end. `0` is an error.

**private.** A member of a class, declared with `private` in front, that only the methods of that class can use. See [private members](classes.md#private-members).

**pure function.** A function declared `pure func` that may not use a global variable, change a field or call a function of the program that is not itself pure.

**quantifier.** The part of a pattern that says how many times the item before it repeats: `4`, `2~5`, `+`, `*`, `?`.

**REPL / shell.** `cuffsh`, the interactive shell: it reads an entry, runs it in one long-lived session and shows what it prints. See [`cuffsh`](cuffsh.md).

**return type.** The type written before the name of a function, `func number area(...)`: what it gives. See [returning values](language.md#63-returning-values).

**sandbox.** The folder that modules and `DLC:filesystem` may reach: the script's own folder, or the `--root` the host chose; for `DLC:filesystem` also what `--allow-read` and `--allow-write` add. See [Modules](../guide/modules.md#the-sandbox).

**self.** Inside a method, the object the method was called on. A field is always reached as `self.name`.

**session.** A running interpreter that keeps its variables and functions between pieces of a program: a `cuff::Engine` that lives on (`Session` is its 5.x name); `cuffsh` uses one. See [C++ API](cpp-api.md#cuffengine).

**slice.** A part of a list or string taken with `x[start~end]`, both ends included.

**step.** What `--max-steps` counts: loop iterations plus calls of the program's own functions. Library functions are not counted.

**super.** Inside a method of a child class, `super.name(...)` calls the parent's version of the method on the same object. See [inheritance](classes.md#inheritance).

**task.** A call of an `async` function that goes on by itself: it runs when the code that is running waits or ends, waits in turn without holding the others up, and gives its result to an `await` of its `Task`. One task runs at a time. See [tasks](language.md#65-asynchronous-functions-and-tasks).

**token.** The smallest piece of a program the tokenizer produces: a word, a number, a string, an operator. In a pattern, a *token* is a word in brackets such as `[num]`.

**type.** One of `any`, `number`, `str`, `boolean`, `list`, `map`, `match`, `pattern`, `object`, `empty`, or the name of a class. A declaration needs the type of the variable it declares, and the variable keeps it.

**with.** The block `with object do: ... end`, inside which the members of the object can be used by their plain names. See [the `with` block](classes.md#the-with-block).
