# Frequently asked questions

Short answers to the questions people ask first. Each answer links to the page that explains it fully. Every example that has its output shown under it is run by the documentation checks.

## Getting started

**What do I need to run CuffScript?** A C++17 compiler and `make`; there is nothing else to install, because the engine is a set of headers. See [Installation](installation.md).

**What is the file extension?** `.cuff`. A program is plain UTF-8 text, and `cuffc` reads it from a file or from standard input.

**Is it compiled or interpreted?** Interpreted, by way of bytecode. The engine reads a program, builds a syntax tree, and compiles each function and each top-level statement into instructions for its own small machine the first time it is needed, in memory and while the program runs. There is no separate compile step and nothing is written to disk: you run the `.cuff` file. See [Architecture](../internals/architecture.md) and [The bytecode machine](../internals/bytecode.md).

**Can I run it in a browser?** Yes: the engine builds to WebAssembly, and the `cuffscript-wasm` npm package ships the result. See [Embedding the engine](embedding.md#webassembly-and-npm).

**Where can I try a line quickly?** In the interactive shell, `cuffsh`. Variables and functions stay defined between entries. See the [`cuffsh` reference](../reference/cuffsh.md).

## The language

**Why does `=` store a value but not compare?** `=` always stores, in a declaration (`number n = 1`) and in an assignment (`n = 2`), and comparing is the word `is`, so the two never mix. Writing `=` where a comparison is meant gives an error that says to write `is`.

**How do I compare two values?** With `is` and `is not`. There is no `==` or `!=`. Values of different types are never equal, so `"1" is 1` is false. `is` always compares values, whatever is on its right.

**How do I test whether a text has a certain shape?** With `matches` and a pattern: `code matches p"[up]2-[num]4"`. See [text and patterns](text-and-patterns.md).

**Why is `count is "5"` false when `count` is 5?** A number and a string are different types and are never equal. Compare like with like: `count is 5`, or `to_str(count) is "5"`.

```cuff
number count = 5
print(count is 5, to_str(count) is "5")
```

```output
true true
```

**Why is `1 < 2 < 3` an error?** Comparisons do not chain. It is read as `(1 < 2) < 3`, and that compares a boolean with a number. Write `1 < 2 and 2 < 3`.

**How do I loop over a list?** With `loop each`. It visits every element, and an empty list simply runs the body no times:

```cuff
list items = []
loop each number item in items do:
    print(item)
end
print("nothing to show")
loop each str name in ["tea", "milk"] do:
    print(name)
end
```

```output
nothing to show
tea
milk
```

**Why does a `loop repeat` over an empty list run twice?** A `repeat` range counts down when the start is larger, so `1 ~ length(items)` with an empty list is `1 ~ 0`, which runs twice. With a step the loop only counts that way, so `1 ~ length(items) by 1` does not run at all. For the elements themselves use `loop each`, which has no such question.

**How do I loop over a map?** `loop each` visits its keys, in the order they were added:

```cuff
map prices = {"tea": 3, "milk": 2}
loop each [str name, number price] in prices do:
    print(name, price)
end
```

```output
tea 3
milk 2
```

**Is there a `continue`?** Yes, it is called `skip`: it ends the current pass of the nearest loop and starts the next one. `stop` ends the loop.

**How do I get the last element?** With a negative position: `items[-1]`. Positions start at 1, and position `0` is an error.

**Why did changing one list change another?** Lists and maps are shared, not copied: `list b = a` gives `b` the same list. Make a copy with `copy`:

```cuff
list a = [1, 2]
list same = a
list copy = copy(a)
add 3 to a
print(same, copy)
```

```output
[1, 2, 3] [1, 2]
```

**Can I add to a list inside another list?** Yes. An assignment, `add` and `remove` take any place, however deep:

```cuff
list grid = [[1], [2]]
add 5 to grid[1]
grid[2][1] = 9
print(grid)
```

```output
[[1, 5], [9]]
```

**Can I return several values?** Return a list, `return [low, high]`, and take it apart where you call the function: `[number low, number high] = range_of(items)`. See [several variables from one list](../reference/language.md#34-several-variables-from-one-list).

**Is there a `++`?** No, but there is `+=`: `count += 1`. `-=`, `*=` and `/=` work the same way, on a variable, a list item, a map entry or a field. They are statements and give no value.

**Why did `xs += [4]` not change the other name of the list?** `xs += [4]` is `xs = xs + [4]`, and `+` makes a new list. To change the list that both names refer to, use `add 4 to xs`.

**Do I have to write types?** A variable always has one, and `any` holds everything. The type of a parameter and of what a function returns is optional: `func number area(number width, number height) do:`. What is written is held to, and the more there is of it, the more the
[check before a run](../reference/check.md) can find. See [types](../reference/language.md#2-types-and-values).

**Can I pass a function to another function?** No. A function is not a value, so there is nothing to store in a variable or hand to a call, and there are no closures. A function can call other functions by name.

**What is `empty`?** The value that means "nothing": the result of `find` when there is no match, of a function that returns nothing, and of `null` in JSON. Test for it with `is empty`.

**How do I read a number from the keyboard?** Read the text and convert it, with a fallback for text that is not a number:

```cuff
number age = to_number(input("Age? ")) or_else do:
    print("that was not a number")
    age = 0
end
```

**How do I print a number with two decimals?** Numbers do not keep trailing zeros, so `2.50` prints as `2.5`. [`math_to_fixed(x, 2)`](../reference/dlc/math.md#a-fixed-number-of-decimals), or `x.to_fixed(2)`, gives the text `2.50`; `str_pad_left` lines a column of them up.

## Classes

**When do I need a class?** When several values belong together and several functions work on them, such as a player with a name, a score and things it can do. A map and a few functions work too; a class adds fixed field names (a misspelt one is an error) and a place for the functions. See [Classes and objects](classes-and-objects.md).

**Why does a method say "undefined variable" for a field?** Inside a method a field is always written `self.name`; a bare `name` is a variable of the method. (Inside a [`with` block](../reference/classes.md#the-with-block) the plain name of a member works.)

**Why does reading a field give E4-033?** The class does not declare a field of that name, and the field set of a class is fixed. The message lists the fields the class has; the usual cause is a misspelling.

**Why is my object changed when I changed another one?** Objects are shared, not copied, like lists: `Player b = a` gives `b` the same object. Use `a.copy()` for a separate one. See [objects are values](../reference/classes.md#objects-are-values).

**Can I pass a method to another function?** No. Methods, like functions, are not values: `player.sayhello` without parentheses is an error. Pass the object and call the method inside.

## Errors

**Why does my program print nothing, only an error on its last line?** The report says `Check Error`: the program was looked through before it started, and that line cannot work whenever it is reached. Correct it, or run the program as far as it goes with `cuffc --no-check`. See [the check before a run](../reference/check.md).

**Why does my async function not run where I call it?** A call without `await` starts a task, which runs when the program waits for something or reaches its end. Write `await f()` to run it there and then, or keep the `Task` it gives and `await` that when you need the result. See [tasks](../reference/language.md#65-asynchronous-functions-and-tasks).

**What does "function 'x' is already declared in this file" mean?** Two functions of one name at the top level of one file (`E2-010`). Only one of them can be meant, so rename or remove the other.

**What does "global variable 'x' is not visible inside a function" mean?** A function sees only its own variables. Name the global one first with `global x`. See [scope](../reference/language.md#7-scope).

```cuff
number total = 0
func add_to_total(number amount) do:
    global total
    total += amount
end
add_to_total(5)
add_to_total(7)
print(total)
```

```output
12
```

**What does "'return' with a value can only be used inside a function" mean?** A `return` with a value was written outside any function, at the top level of the program. Put the code in a function, or show the value with `print`.

**Why does `or_else` not run when `match` finds nothing?** Finding nothing is a normal result (`empty`), not an error. Use `is empty`. `or_else` is for errors; see [errors and debugging](errors-and-debugging.md).

**Why does my pattern match the wrong thing?** Two common causes: a misspelled token such as `[nun]` is read as a set of letters instead of being rejected, and `matches` needs the **whole** text to fit (use `find` to look inside). See [text and patterns](text-and-patterns.md#mistakes-to-watch-for).

**Why does `p"<b>"` give a pattern error?** `<` and `>` open and close a named capture. Escape them as `\<` and `\>` to match angle brackets: `p"\<b\>"`.

**An error message points at the wrong line.** The line and column in a report are where the engine gave up, which for a missing `end` is the end of the file; the hint names the line that opened the block. See [reading an error report](errors-and-debugging.md#reading-an-error-report).

## Libraries and the outside world

**How do I read a file?** `use DLC:filesystem`, then `file_read` or `file_readlines`. Files must be inside the script's folder, unless `cuffc` is started with [`--allow-read`](../reference/dlc/filesystem.md#files-outside-the-folder). See [`DLC:filesystem`](../reference/dlc/filesystem.md).

**How do I make an HTTP request?** `use DLC:network`, then `network_get`, `network_post`, or `network_request` for other methods (`PUT`, `DELETE`) and for headers. It is plain HTTP only: there is no TLS, so `https://` addresses are refused. See [`DLC:network`](../reference/dlc/network.md).

**Why are letters such as `é` or `한` garbled when PowerShell handles the output?** `cuffc` always writes UTF-8, and a console it writes to itself shows that correctly. When PowerShell takes the output first, as it does for a variable (`$out = cuffc app.cuff`), a pipe or `ForEach-Object -Parallel`, PowerShell decides how to read the bytes, and by default it uses the code page of the system. Tell it that they are UTF-8, for the session or in your `$PROFILE`:

```powershell
[Console]::OutputEncoding = [Text.Encoding]::UTF8
```

**Is the random generator suitable for passwords?** No. See [`DLC:random`](../reference/dlc/random.md).

## Running other people's scripts

**Is it safe to run a script I did not write?** The engine is built so that a script can fail but not crash the host, and file and network access are confined or can be switched off. It does **not** stop a script from running forever unless you tell it to. Give `--max-steps` and `--timeout`, switch off what the script does not need with
`--no-network` and `--no-filesystem`, and read [Running untrusted scripts](untrusted-scripts.md).

**My script hangs.** A loop that never ends. Run it with `--timeout 2000` and it ends with an error that shows where it was.

## The shell

**Shift+Enter does not insert a new line.** Many terminals cannot tell Shift+Enter from Enter. Use **Alt+Enter**. See [Does Shift+Enter work in my terminal?](../reference/cuffsh.md#does-shiftenter-work-in-my-terminal)

**`cuffsh` says it has no console in Git Bash and exits.** Git Bash (mintty) gives Windows programs no console. Run it from cmd, PowerShell or Windows Terminal, or with `winpty`.
