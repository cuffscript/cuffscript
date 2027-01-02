# Modules

A program can be split into files. `use name from ./folder` loads `./folder/name.cuff` and runs it once. Its functions and classes
can then be used by their names, and its variables as `name.variable`.

```text
project/
    main.cuff
    lib/
        ratio.cuff
```

`lib/ratio.cuff`:

```cuff
func ratio(number a, number b) do:
    return a / b
end
```

`main.cuff`:

```cuff
use ratio from ./lib
print(ratio(10, 4))
```

Running `cuffc main.cuff` prints `2.5`.

The same thing in one runnable piece, which writes the module file first (see [`DLC:filesystem`](../reference/dlc/filesystem.md)) and loads it from the folder of
the script, written as `.`:

```cuff
use DLC:filesystem
file_write("greeter.cuff", "func greet(str name) do:\n    return \"Hello, \" + name + \"!\"\nend\nnumber visits = 0\n")

use greeter from .
print(greet("Ann"), greeter.visits)
```

```output
Hello, Ann! 0
```

## Writing the path

`use [name] from [folder]` has a bare module name, the word `from`, and the folder that holds the file.

- The module name is the file name without `.cuff`: `use ratio from ./lib` loads `ratio.cuff`. Writing the extension (`use ratio.cuff from ...`) is a syntax error.
- The folder is written with forward slashes on every platform; a backslash is a syntax error. A trailing slash is fine, and the folder `.` is the script's own folder.
- The folder is resolved against the folder of the **running script**, wherever the `use` appears: a module that loads another module writes the path as if it were in the
  script's own folder, not its own. `./` at the front is the usual way to write it, but `use ratio from lib` means the same as `use ratio from ./lib`.
- The path may contain `..` as long as the place it ends up in is still inside the allowed area (see the sandbox below).
- A folder whose name has a space or a letter that is not English goes in quotes: `use ratio from "./my lib"`. [What a path without quotes can hold](../reference/language.md#92-your-own-modules-use--from-) is in the reference.
- A `use` statement stays on one line.

## What loading does

- A module's code runs once, at the first `use` that loads it. Later `use` statements for it, including circular ones (two modules that load each other), do nothing and are not an error:

  ```cuff
  use DLC:filesystem
  file_write("counter.cuff", "print(\"loading counter\")\nnumber start = 10\n")
  use counter from .
  use counter from .
  print(counter.start)
  ```

  ```output
  loading counter
  10
  ```

- A module's functions are available to the whole program, so a module can load another module and use its functions directly:

  ```cuff
  use DLC:filesystem
  file_write("a.cuff", "func fa() do:\n    return 1\nend\n")
  file_write("b.cuff", "use a from .\nfunc fb() do:\n    return fa() + 1\nend\n")
  use b from .
  print(fb())
  ```

  ```output
  2
  ```

- A module's classes are available to the whole program as well:

  ```cuff
  use DLC:filesystem
  file_write("shapes.cuff", "class Square do:\n    number side = 1\n    func area() do:\n        return self.side * self.side\n    end\nend\n")
  use shapes from .
  Square s = Square()
  s.side = 3
  print(s.area())
  ```

  ```output
  9
  ```

- Modules may load modules; the nesting is limited (see [limits](../reference/limits.md)).
- The libraries a module loads with `use DLC:...` stay available to the whole program, because a library is loaded into the program, not into one file.

## The variables of a module

The variables that a module declares at its top level are its own. Its functions reach them with `global`, as the functions of any program do, and it makes no
difference when or from where they are called. The file that uses the module reads them by the name of the module, a dot and their own name:

```cuff
use DLC:filesystem
file_write("price.cuff", "number rate = 10\n\nfunc with_tax(number price) do:\n    global rate\n    return price + price * rate / 100\nend\n\nfunc set_rate(number percent) do:\n    global rate\n    rate = percent\nend\n")

use price from .
number rate = 3
print(with_tax(1000), price.rate, rate)
set_rate(20)
print(with_tax(1000), price.rate, rate)
```

```output
1100 10 3
1200 20 3
```

`price.cuff` reads, written out:

```cuff
number rate = 10

func with_tax(number price) do:
    global rate
    return price + price * rate / 100
end

func set_rate(number percent) do:
    global rate
    rate = percent
end
```

- **The names do not mix.** The program's own `rate` above is another variable, and two modules may each have a `rate`.
- **Only the module changes its variables.** `price.rate = 20` is an error ([`E2-007`](../reference/errors.md#e2-007)), and so is `add ... to` or `remove ... from` at a place that starts like this. A module that wants a variable to be changed has a
  function for it, as `set_rate` above. A list, a map or an object is shared as it is [everywhere else](phenomena.md#lists-maps-and-objects-are-shared-numbers-and-text-are-copied): a variable that was given `price.items` holds the list of the module itself.
- **The name of the module belongs to the file that wrote `use`,** to all of it, its functions included, and no `global` is needed for it. Another file that wants to read the same module has a `use` of its own, which does not run the module again.
- **A `pure` function cannot read a variable of a module,** as it cannot read any other variable of a top level ([`E4-027`](../reference/errors.md#e4-027)).
- **Functions and classes have no prefix.** They belong to the whole program and are called by their names alone: `with_tax(1000)`, not `price.with_tax(1000)`.
- **A module does not see the variables of the program that loads it.** Give its functions what they need as arguments.

A module that reads another one while that is still running, which happens when two modules load each other, finds the variables that have been declared up to then. The others are an error that says so ([`E4-001`](../reference/errors.md#e4-001)).

### The program itself

The file of the program can be used like any other. It is running already, so it is not run again: `use main from .` in a module lets that module read the variables of `main.cuff` as `main.score`. That works for a program that `cuffc` or `cuffsh` has been given as a file. A text from standard
input has no file, and a [host](embedding.md#options) says which file its program came from.

### When the name means two things

`price.rate` is also how a field of an object is read. So in one function, or at the top level of a file, a name is either a module that is read like this or a variable, wherever in the function the two are written. Both together are refused with [`E2-011`](../reference/errors.md#e2-011): give the
variable another name. A function that has a parameter `price` and reads nothing of the module is not affected.

In a [`with` block](../reference/classes.md#the-with-block) a member of the object comes before every other name, and so it does here: when the object has a field `price`, `price.rate` is a field of that field. Only when it has none is it the variable of the module.

Two modules from different folders can have one name, and the functions of both can be called. The name says nothing then, and reading a variable by it is an error ([`E4-001`](../reference/errors.md#e4-001)): rename the file of one of them. The variables of a module whose name is a
[reserved word](../reference/language.md) cannot be read from outside.

## The sandbox

By default a module may be loaded only from the folder of the script, or from below it. An absolute path, or a path that climbs out of that folder, is refused with
[`E5-006`](../reference/errors.md#e5-006) before any file is touched. `--root <dir>` (or `Engine::Options::rootDir`) widens the allowed area to everything under `<dir>`:

```sh
cuffc --root /srv/shared app/main.cuff
```

The same root also confines [`DLC:filesystem`](../reference/dlc/filesystem.md), so widening one widens both. Links that lead out of the root are refused. When a script comes from
standard input, or in the interactive shell, the current directory takes the place of the script's folder.

## When a module fails

| Problem | Error |
| :--- | :--- |
| The file does not exist | [`E5-001`](../reference/errors.md#e5-001) |
| The file does not parse | [`E5-002`](../reference/errors.md#e5-002) |
| The path leaves the allowed folder, or is absolute | [`E5-006`](../reference/errors.md#e5-006) |
| Modules nested too deeply, or a file larger than the source limit | [`E5-007`](../reference/errors.md#e5-007) |

A module that ends with an error has not been loaded. Its error can be caught like any other, and a later `use` of the same file runs it again from the start. What it declared before it
failed is in nobody's way: the functions and classes of the next module, the same one or another, take the place of those of the same name. So a program can go on with a second file when the first one fails:

```cuff
use DLC:filesystem
file_write("fast.cuff", "class Store do:\n    str kind = \"fast\"\nend\nfail \"no room for the fast one\"\n")
file_write("plain.cuff", "class Store do:\n    str kind = \"plain\"\nend\n")
use fast from . or_else as Error e do:
    print(e.message)
    use plain from .
end
print(Store().kind)
```

```output
no room for the fast one
plain
```

An object that was made before keeps the class that it was made of, which is another one than the class that has the name now. A module that was loaded meanwhile and reads variables of the one that
failed reads those of the one that is loaded in its place.

An error inside a module is reported against that module's file and line; see
[errors inside an imported file](errors-and-debugging.md#errors-inside-an-imported-file). These errors can be caught with `or_else`, like any run-time error.
