# A tour of the language

Every example on this page is run by the documentation checks, so the output shown is what you get. The
[language reference](../reference/language.md) is the complete definition; this page is the short way in.

## Values and variables

```cuff
number age = 25
str name = "Ann"
boolean active = true
list scores = [90, 85, 77]
map profile = {"name": "Ann", "city": "Seoul"}
age = 26
print(name, age, active)
print(scores, profile)
```

```output
Ann 26 true
[90, 85, 77] {"name": "Ann", "city": "Seoul"}
```

A declaration names a type, a name and a value, and the variable keeps that type: `age = 26` stores a new value, and a value of another type is an error. `any` is the type of a variable that holds different kinds of values. A constant is written
`constant number MAX = 10`, with a name in capitals, and cannot be changed. Neither can anything inside it, when it holds a list, a map or an object.

## Comments

A comment starts with `note:` and runs to the end of the line, on its own line or after code. A comment that spans several lines starts with
`note:` as the last thing on its line and ends at the word `endnote`:

```cuff
note: a comment on its own line
number total = 0   note: a comment after code

note:
A block comment can span several lines
and ends at the word below.
endnote
print(total)
```

```output
0
```

## Text

Strings use double quotes, `+` joins them, and an f-string puts values into text. Positions start at 1, and
a negative position counts from the end.

```cuff
str city = "Seoul"
print("Hello, " + city + "!")
print(f"{city} has {1 + 1} syllables")
print(city[1], city[-1], city[2~4])
```

```output
Hello, Seoul!
Seoul has 2 syllables
S l eou
```

`a~b` takes positions `a` through `b`, both included.

## Deciding

Equality is written `is` and `is not`, and a comparison works on two numbers or two strings.

```cuff
number temp = 18
if temp > 25 do:
    print("hot")
else if temp > 15 do:
    print("mild")
else do:
    print("cold")
end
```

```output
mild
```

Every value can be used as a condition. These are *false*: `false`, `0`, `empty`, the empty string, an empty list and an empty map. Everything else is true, including the
string `"0"` and a list that holds only a zero.

```cuff
print(to_boolean(0), to_boolean("0"), to_boolean([]), to_boolean([0]))
if [] do:
    print("never")
else do:
    print("an empty list is falsy")
end
```

```output
false true false true
an empty list is falsy
```

`and` and `or` combine conditions and `!` reverses one. `a and b` stops as soon as `a` is false, and `a or b` as soon
as `a` is true. `%` gives the remainder of a division and `**` raises to a power.

```cuff
number hour = 14
if hour >= 9 and hour < 18 do:
    print("open")
end
print(hour % 12, 2 ** 5)
```

```output
open
2 32
```

## Repeating

```cuff
loop repeat number i = 1 ~ 3 do:
    print(i * i)
end

number n = 1
loop while n < 20 do:
    n *= 3
end
print(n)
```

```output
1
4
9
27
```

A range counts down when it starts higher (`3 ~ 1`), and `by` gives it a step: `0 ~ 60 by 15`. A range with a step may be empty, so `1 ~ length(items) by 1` is the way to count the positions of a list that may have none.

`loop each` visits the elements of a list, the keys of a map or the characters of a text, and `skip` goes on with the next pass. `stop` ends the nearest loop. A loop does not open a new scope: `i` and `n` are still there afterwards.

```cuff
loop each str word in ["red", "", "blue"] do:
    if word is "" do:
        skip
    end
    print(word)
end
```

```output
red
blue
```

Names in brackets take each element apart: a list in a list into its items, and over a map the key and its value.

```cuff
loop each [str name, number score] in [["Ann", 90], ["Bob", 72]] do:
    print(name, score)
end
loop each [str item, number count] in {"tea": 3, "milk": 0} do:
    print(item, count)
end
```

```output
Ann 90
Bob 72
tea 3
milk 0
```

## Lists and maps

```cuff
list items = [10, 20]
add 30 to items
items[1] = 11
remove at 2 from items
print(items)

map stock = {"apples": 3}
stock["pears"] = 5
stock["apples"] += 1
print(stock["pears"], stock)
```

```output
[11, 30]
5 {"apples": 4, "pears": 5}
```

`remove at 2 from items` takes out the element at position 2; `remove 30 from items` would take out the first element equal to `30` instead. Lists and maps are shared, not copied: if two names refer to the same list, a change through one shows through the
other; `copy(items)` makes an independent list. Assignment, `add` and `remove` work on anything that holds a value, however deep: `add 5 to grid[1]` appends to the inner list, and `grid[2][3] = 0` changes one item. `+=`, `-=`, `*=` and `/=` change what is there. The [list](../reference/dlc/list.md) and [map](../reference/dlc/map.md) libraries add sorting, joining, keys
and more.

## Functions

```cuff
func announce(str text) do:
    print(">> " + text)
end

func number sum(number a, number b) do:
    return a + b
end

announce("start")
print(sum(2, 3))
```

```output
>> start
5
```

`return value` gives a value back from any function, and a function that ends without one gives `empty`. The type before a function's name (`func number sum`) says what it gives, and every `return` is held to it; without one it may give anything. Every parameter has a type (`number a`; `any` takes a value of any type), which is checked at
the call, and may have a default (`str greeting = "Hello"`). Functions can call themselves, and a function may be called above the line that declares it. A short function fits on one line: `func twice(number x) do: return x * 2 end`. There are no
closures: a function does not see your global variables unless it asks, with `global x`.

To give back several values, return a list. Names in brackets declare a variable for each of its items:

```cuff
func list divide(number a, number b) do:
    return [(a - a % b) / b, a % b]
end

[number whole, number rest] = divide(17, 5)
print(whole, rest)
```

```output
3 2
```

### Global variables and functions

A function sees only its own variables and its parameters. To use or change a variable of the main program, name it with `global` first:

```cuff
number counter = 0

func bump() do:
    global counter
    counter += 1
end

bump()
bump()
print(counter)
```

```output
2
```

Constants are bridged the same way, to read them. Functions are the exception: every function can be called from any other, with no bridge. A function that does not need
the outside world can say so with `pure`, which makes any use of a global an error:

```cuff
pure func square(number n) do:
    return n * n
end
print(square(7))
```

```output
49
```

### Tasks: functions that run alongside

Calling an `async` function without `await` starts a **task** and gives a `Task` at once; the program goes on. The task runs
when the program waits for something, and `await` of the task waits for it and gives its result:

```cuff
use DLC:time

async func cook(str dish, number minutes) do:
    time_sleep(minutes / 100)
    print(dish + " done")
    return dish
end

Task soup = cook("soup", 20)
Task rice = cook("rice", 10)
print("both on the stove")
print("served: " + await soup + " and " + await rice)
```

```output
both on the stove
rice done
soup done
served: soup and rice
```

The two waits overlap, so the program takes as long as the soup, not as long as both. Nothing runs in parallel: one thing
runs at a time, and it is while one waits that the others run. `await cook("tea", 1)` runs a call right there, as an ordinary
call. A call written on its own line, `cook("tea", 1)`, starts a task that nobody waits for; it runs when the program waits, or
at its end. More is in [the language reference](../reference/language.md#65-asynchronous-functions-and-tasks).

## Handling errors

An `or_else` block runs if the statement before it fails with an error that can be caught:

```cuff
number n = to_number("abc") or_else do:
    print("not a number, using 1")
    n = 1
end
print(n)
```

```output
not a number, using 1
1
```

`or_else as Error err` hands the handler the error as an object, with a `message`, a `code` and the line where it happened, and `fail` raises an error of your own:

```cuff
func half(number n) do:
    if n % 2 is not 0 do:
        fail f"{n} is odd"
    end
    return n / 2
end

print(half(7)) or_else as Error err do:
    print(err.code, err.message)
end
```

```output
E7-001 7 is odd
```

`Error` takes every error. A class of your own (`class NotFound extends Error do: end`) in its place takes only the errors of that class and leaves the others alone.

Many mistakes never get that far: a misspelt name or a `str` stored in a `number` is reported [before the program starts](../reference/check.md).

Which errors can be caught is in the [error catalogue](../reference/errors.md), and
[errors and debugging](errors-and-debugging.md) shows how to read and handle them.

## Using libraries

```cuff
use DLC:math
use DLC:string
print(math_sqrt(81), str_upper("done"), length("한글"))
```

```output
9 DONE 2
```

## Searching text

A pattern describes text by shape instead of by exact characters. It is written `p"..."`, and a few functions take it: `match`, `find`, `find_all`, `replace`, `replace_all`, `split` and `count`, with the text first.

```cuff
str code = "order SN-2024-0042 shipped"
any found = match(code, p"SN-([num]4)-([num]+)")
if found do:
    print("matched")
end
print(find(code, p"[num]4"))
```

```output
matched
2024
```

`matches` tests whether a whole text fits a pattern, and the flag `i` after the pattern ignores case. `is` only ever compares values:

```cuff
str answer = "yes"
if answer matches p"YES"i do:
    print("case does not matter with the i flag")
end

str code = "AB-1234"
if code matches p"[up]2-[num]4" do:
    print("shape matches")
end
if code is "AB" do:
    print("never: is compares whole values")
end
print(find(code, p"[num]+"))
```

```output
case does not matter with the i flag
shape matches
1234
```

[Text and patterns](text-and-patterns.md) builds this up step by step.

## Classes and objects

A class describes a kind of thing, and objects made from it each carry their own values. Methods use `self`, a child class `extends` its parent, and `with` saves repeating an object's name:

```cuff
class Counter do:
    number count = 0

    func bump() do:
        self.count += 1
    end
end

class LoudCounter extends Counter do:
    func bump() do:
        super.bump()
        print("count is", self.count)
    end
end

LoudCounter c = LoudCounter()
c.bump()
with c do:
    bump()
end
```

```output
count is 1
count is 2
```

[Classes and objects](classes-and-objects.md) teaches this step by step.

## Splitting a program into files

`use name from ./folder` loads `./folder/name.cuff`. Its functions are called by their names, and its variables are read as `name.variable`. See [Modules](modules.md).

## What is not here

No closures and no function values, no `==` or `!=` (equality is `is`), and no multiple inheritance. The
language is small on purpose, and the [reference](../reference/language.md) says exactly what is and is not
allowed.
