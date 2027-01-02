# CuffScript (Cuff) Language Specification

This document defines the CuffScript language as implemented by this repository's engine: what a
program may contain, what each construct means, and what a script can rely on while it runs.

**Related documents**

- [Classes and objects](classes.md): classes, objects, inheritance, the `with` block and error objects.
- [Grammar](grammar.md): the exact shapes the parser accepts.
- [Pattern syntax](patterns.md): the pattern language used by pattern literals (`p"..."`), `matches`, `find`,
  `replace`, `split` and `count`.
- [Libraries](dlc/README.md), [built-in functions](builtins.md), [error catalogue](errors.md),
  [limits](limits.md) and [the command line](cuffc.md): the parts of the language's surface that are
  generated from, or checked against, the engine itself.
- [The check before a run](check.md): the mistakes that are reported before a program starts.
- [Design notes](../internals/design-notes.md): how this engine behaves where the language leaves room,
  why, and how that changed over time.
- [Running untrusted scripts](../guide/untrusted-scripts.md): what a host that runs untrusted scripts must configure.
- [Extending the engine](../contributing/extending.md): how to add features.

**Contents**

- [1. Lexical structure](#1-lexical-structure)
- [2. Types and values](#2-types-and-values)
- [3. Variables and constants](#3-variables-and-constants)
- [4. Expressions](#4-expressions)
- [5. Statements](#5-statements)
- [6. Functions](#6-functions)
- [7. Scope](#7-scope)
- [8. Errors and `or_else`](#8-errors-and-or_else)
- [9. Modules and libraries](#9-modules-and-libraries)
- [10. Built-in functions and libraries](#10-built-in-functions-and-libraries)
- [11. Running programs](#11-running-programs)
- [Appendix A: A complete program](#appendix-a-a-complete-program)
- [Appendix B: Error catalogue](#appendix-b-error-catalogue)

**Conventions**

- In a syntax summary, `[placeholder]` marks a part you replace with your own code.
- Code blocks tagged `cuff` show complete statements. Where a block uses a variable it does not
  define, assume an earlier line defined it; `...` stands for code that is not shown.
- *Error* means the program stops with a diagnostic whose code has the form `E<category>-<nnn>`
  (see [section 8](#8-errors-and-or_else) and the [error catalogue](errors.md)), unless
  `or_else` recovers from it.
- Within this document, `or_else`, `global` and similar constructs are cited by name;
  other documents cite sections of this one by title, so renumbering never breaks them.

---

## 1. Lexical structure

### 1.1 Source text

A program is UTF-8 text. Lines end with LF or CRLF, and another carriage return between tokens is white space. A program has a size limit (see [limits](limits.md)). A UTF-8 byte order mark at the start is ignored.
Strings and comments may contain any Unicode text; everything else is ASCII. The engine does not check that the text inside a string literal is valid UTF-8, and passes it through unchanged.

### 1.2 Lines, blocks and indentation

A statement is written on one line. The exception is inside brackets: from an opening `(`, `[` or `{` to its closing one a line break counts as a space, whatever the brackets are for: a call, a list, a map, an index, a parameter list or a part of an expression. A long condition is therefore put into parentheses:

```cuff
number age = 30
boolean member = true
if (age >= 18
    and member) do:
        print("welcome")
end
```

```output
welcome
```

A line inside brackets may be indented in any way: only the first line of a statement counts for the blocks. Outside brackets a line cannot end in the middle of an expression: `number x = 1 +` is a syntax error. A list or map literal may end with a trailing comma; a call or a parameter list may not.

A block statement (`if`, `loop`, `with`, `func`, `class`, and the
`or_else` handler) opens with `do:` at the end of its header line, holds a body of further
statements, and is closed by `end`. Every block needs its own `end`; a missing or surplus `end` is a
syntax error.

```cuff
if score >= 90 do:
    print("Excellent")
else if score >= 80 do:
    print("Good")
else do:
    print("Keep going")
end
```

- Write each body line one level deeper than its header, and every line of the body at the same level. Indent with spaces or
  tabs (a tab counts as four columns) and use one style within a file.
- A body on its own lines that is not indented is a syntax error (`expected the lines of the block to be indented`), and so is a
  line indented deeper than the rest of the body (`unexpected indentation`). A line that returns to an indentation level which no
  enclosing block uses is rejected too (`inconsistent indentation`). `end` still closes the block; indentation does not.
- An empty body needs no indentation: `end` (or `else`) may follow the `do:` line directly.
- *One-line form:* when a block's body and its `end` fit on the header's line, no indentation is
  needed (`if x is 1 do: print("one") end`, `func twice(number x) do: return x * 2 end`). A body on the header's line is one statement or none
  (`class Oops extends Error do: end`).
- Blank lines are ignored, and so are lines that hold only spaces or tabs, whether the file uses LF or CRLF line endings;
  such a line is not checked against the indentation of the block around it.

### 1.3 Comments

```cuff
note: a single-line comment, which can also follow code on a line
print("hi") note: like this

note:
A multi-line comment: it starts when `note:` is the last thing on its line, and runs
to the first occurrence of the word below.
endnote
```

A multi-line comment ends at the **first occurrence of the word `endnote`, wherever it appears**,
even in the middle of a line. A longer word that contains it, such as `legendnote` or `endnotes`, does not end the comment. What follows the word on its line depends on where the comment began. After a comment
that began a line, the rest is ignored. After one that began behind code, the statement goes on, as if the comment
were not there:

```cuff
number sum = 1  note:
    the statement is not over
endnote + 5
print(sum)
```

```output
6
```

Do not write that word inside the comment's text. `note` is a reserved word, so it cannot be used as a name.

### 1.4 The colon rule

Every `:` that is not inside a string — in `do:`, `note:`, `DLC:name`, or the `[one:...]` and
`<name:...>` forms of a pattern — has **no space before it**. A space before the colon is a syntax
error, raised before the program runs. A space after it is recommended.

### 1.5 Names and reserved words

A name starts with a letter or `_` and continues with letters, digits and `_`. Letters are ASCII
only. Names are case-sensitive. Variables and functions have separate name spaces, so a variable and
a function may share a name. The name of a class starts with a capital letter (see [classes](classes.md)).

The reserved words, 43 of them, are:

```text
constant global add remove if else loop repeat while each stop skip return fail await use from in to at do end note endnote
func class extends with async pure private or_else self super is matches isa not and or true false empty
```

A reserved word is always reserved: it cannot be the name of a variable, function, parameter, field or loop variable (a syntax error, with a
hint that says so). `as` (after `or_else`), `by` (after the range of a `loop repeat`) and `init` (the name of the method that sets up an object) are not
reserved; they have their meaning only in those places.

The names of the types (`any`, `number`, `str`, `boolean`, `list`, `map`, `match`, `pattern`, `object`, `empty`) and the names of classes are not reserved either. They are read as types only
where a type may stand: at the start of a declaration, before the name of a parameter, before the name of a function, in a field declaration, in `loop repeat` and
`loop each`, and after `or_else as`. Anywhere else they are ordinary
names, so `list list = [1, 2]` declares a list called `list`. The same goes for the names of the built-in functions (`find`, `count`, `copy` and so on): a variable may be called `count`, and a
function of your own with the name of a built-in replaces it.

### 1.6 Literals

| Kind | Form | Notes |
| :--- | :--- | :--- |
| number | `42`, `3.14`, `1e6`, `2.5E-3` | Decimal digits with an optional `.` followed by digits, then an optional exponent: `e` or `E`, an optional sign, and digits (`1e6` is a million, `2.5e-3` is 0.0025). There is no leading or trailing `.`, no digit separators and no hexadecimal, binary or octal form; a letter written against a number (`2x`, `1e`, `0x10`, `1_000`) is `E1-003`. A leading `-` is the unary operator. A number too large for a double is `E1-003`. |
| str | `"text"` or `'text'` | May span lines; each line break in it is one line feed, whether the file's lines end in LF or CRLF. Escapes: `\"` `\'` `\\` `\n` `\t` `\r`; any other `\x` is kept as written (backslash and character), which is what lets patterns contain `\.`. |
| f-string | `f"text {expression} text"` | Double quotes only. See section 4.8. |
| pattern | `p"[num]+"`, `p"hello"i` | A pattern, written in the pattern language and checked when the program is read. Raw: a backslash is not an escape of the string, and `\"` is a quote. Flags `i` and `m` may follow. See section 4.7 and [patterns](patterns.md). |
| boolean | `true`, `false` | |
| empty | `empty` | The "no value" value. |
| list | `[1, "two", [3]]` | Elements may be of any type. |
| map | `{"name": "Ann", "tags": [1, 2]}` | Keys must be strings (`E4-005` otherwise). |

---

## 2. Types and values

| Type | Holds | Falsy when |
| :--- | :--- | :--- |
| `any` | A value of any type, `empty` included (only a variable, parameter, field or loop variable has this type; a value never does) | as the value it holds |
| `number` | An IEEE-754 double, always a finite one (section 4.2) | `0` |
| `str` | UTF-8 text | the empty string |
| `boolean` | `true` or `false` | `false` |
| `list` | An ordered sequence of values | it has no elements |
| `map` | String keys to values, in insertion order | it has no keys |
| `match` | The result of a successful pattern match (see `patterns.md`) | — (a failed match gives `empty`, not a `match` value) |
| `pattern` | A compiled pattern: the value of a `p"..."` literal or of `pattern(text)` | never |
| *a class* | An object made from a class (see [classes](classes.md)); the type `object` stands for any of them | never |
| `Task` | A call of an `async` function that is running, waiting or finished (section 6.5); a built-in class | never |
| `empty` | No value; the only value of the type `empty` | always |

**Truthiness.** `if`, `else if`, `loop while` and `!` accept a value of any type and treat it as
*falsy* or *truthy* by the last column above. `to_boolean(x)` applies the same rule, so
`to_boolean("false")` is `true`: any non-empty string is truthy.

**References.** Lists, maps and objects are references. Assigning one to another variable, or passing it to
a function, shares the same underlying value, so a change made through either name is seen through
both. Numbers, strings, booleans and `empty` behave as values. A list or map that contains itself is
legal; printing and comparing it terminates. Lists, maps and objects that refer only to each other, and to
which nothing else refers any more, are freed while the program runs ([memory](../internals/how-it-works.md#memory)).

**Equality (`is`).** Values of different types are never equal. Numbers compare by value and strings
by content. Lists and maps compare structurally: the same length or keys, with equal elements. Two
circular structures of the same shape compare equal. Two patterns are equal when their text and flags are the same. Two objects are equal only when
they are the same object (not merely equal in their fields).

**Display form.** `print`, f-strings and `to_str` render a value as follows.

| Value | Display |
| :--- | :--- |
| a top-level `str` | the text itself |
| a whole `number` smaller than 10<sup>15</sup> in magnitude | its digits, with no decimal point or exponent (`100`, `-3`, `100000000000000`); `-0` is `0` |
| any other `number` | at most 15 significant digits, in exponent form when the magnitude is very large or small (`0.3`, `1234567.891`, `1e+15`, `1e-06`) |
| `true`, `false`, `empty` | those words |
| a `list` | `[1, "a", [2]]` |
| a `map` | `{"k": "v"}` |
| a `match` | `<match "matched text">` |
| a `pattern` | the literal as written: `p"[num]+"i` |
| an object | the result of its `to_str()` method when its class has one, otherwise `<ClassName>` |

Strings inside a list or map are wrapped in double quotes and are **not** escaped, so a quote or line break inside such a string appears as it is. A list or map that contains itself shows `[...]` or `{...}` where it repeats, and very deep nesting is cut off the same way.

No text of a value is longer than the [string limit](limits.md). Where the display form of a list or map would pass it, `print` writes it up to that point and `...` where it stops, and `to_str` and an f-string, whose result is a `str`, raise `E4-026`.

---

## 3. Variables and constants

### 3.1 Declaring a variable

```cuff
number age = 25
str name = "Ann"
list items = [1, 2, 3]
map profile = {"name": "Ann"}
boolean active = true
any found = empty
```

- A declaration is `[type] [name] = [value]`. The type is one of `any`, `number`, `str`, `list`, `map`, `boolean`, `match`, `pattern`, `object`, `empty`, or the name of a class, and it is required: `x = 5` alone is an assignment (section 3.2), not a declaration. There is no type inference.
- A variable keeps the type it was declared with, and only values of that type can be stored in it (`E4-020`). A class accepts its own objects and those of its
  children, `object` accepts any object, and `any` accepts every value, so a variable that holds values of different types is declared `any`.
- `empty` is a type of its own whose only value is `empty`. The `empty` that a failed `find` or `match` produces is therefore stored in an `any` variable, and tested there with `is empty`.
- A name is declared once in a function, or once at the top level of a program: declaring it again is a syntax error (`E2-010`), whether the second declaration is in the same block, in a block inside the first one's block, or a parameter or loop variable that has the name of a variable declared before. A name declared inside
  a block (an `if`, a loop body, a handler) is free again once that block has ended, so two blocks side by side may declare the same name, and every function starts with no names declared.
- A declaration that runs again, in a loop body or in a function that is called again, creates its variable afresh.

### 3.2 Assigning

```cuff
age = 26
name = "Bob"
```

`[name] = [value]` stores a new value in an existing variable (`E4-001` if there is none) and cannot target a constant (`E4-003`). The value must be of the type the variable was declared with (`E4-020`). Parameters, loop variables and
the name that `or_else as` gives are variables like any other. The same `=` stores into a place: `items[2] = 5`, `profile["name"] = "Bob"`, `player.score = 10` (section 5.1).

`+=`, `-=`, `*=` and `/=` change what is there: `age += 1` is `age = age + 1`, and works for every place too (section 5.1).

### 3.3 Constants

```cuff
constant number MAX_USERS = 100
constant str API_URL = "https://example.com"
```

A constant's name is written entirely in uppercase letters, digits and underscores (`E4-004`
otherwise). Changing a constant is an error (`E4-003`).

A declaration that fails gives no constant. With an `or_else`, the name is there, holds `empty`, and can be given another value, so a constant may have a fallback:

```cuff
constant number PORT = to_number("eighty") or_else do:
    PORT = 80
end
print(PORT)
```

```output
80
```

A constant is read-only as a whole: its name cannot be given another value, and nothing in the value it holds can be changed. That goes for every type and at any
depth. When a constant holds a list, a map or an object, everything inside it belongs to the constant too: the elements, the entries, the fields, and what those hold.

The property belongs to the value, not to the name, so there is no way around it. A change is `E4-003` whether it is made through the constant's name, through a variable, a parameter or a
loop variable that refers to the same thing, in a [`with` block](classes.md#the-with-block), or by a method that assigns to a field of the constant object it is called on:

```cuff
class Counter do:
    number count = 0
    func up() do:
        self.count += 1
    end
end
constant map START = {"levels": [1, 2], "counter": Counter()}
list levels = START["levels"]
add 3 to levels or_else as Error e do:
    print(e.message)
end
START["counter"].up() or_else as Error e do:
    print(e.message)
end
print(START["levels"], START["counter"].count)
```

```output
cannot change this list: it belongs to a constant, which is read-only under every name
cannot change this Counter: it belongs to a constant, which is read-only under every name
[1, 2] 0
```

**A constant has a value of its own.** What is stored in it and is also held elsewhere, by a variable, a list or an object, is copied as the constant is created: the list `source` below can
change, and `SNAPSHOT` does not. The copy goes all the way down, and keeps the shape: what was shared in two places of the value is shared in the constant, and lists or objects that refer to each other
in a ring still do. A value that nothing else holds, such as a list written in the declaration, is not copied but made read-only where it is. So a constant that is made from an object is another object
than that one (`is` tells them apart), and to keep a reference to an object that goes on changing, use a variable.

**`copy` gives a value that can be changed**, at any depth, also when what it copies belongs to a constant (see [`copy`](builtins.md)):

```cuff
list source = [1, 2, 3]
constant list SNAPSHOT = source
add 99 to source
list mine = copy(SNAPSHOT)
add 4 to mine
print(source, SNAPSHOT, mine)
```

```output
[1, 2, 3, 99] [1, 2, 3] [1, 2, 3, 4]
```

An operator or a function that makes a new list, such as `SNAPSHOT + [4]`, a slice or `list_sort(SNAPSHOT)`, gives an ordinary one, whose elements are those of the constant. A `constant` field of a class protects
its value in the same way, once the object is made ([fields](classes.md#fields)). An `Error` that a constant holds can be raised with `fail`: what is raised is a copy, which gets the place and the backtrace.

### 3.4 Several variables from one list

Names in brackets declare a variable for each item of a list. That is how a function that returns several values in a list is used:

```cuff
func list range_of(list numbers) do:
    number low = numbers[1]
    number high = numbers[1]
    loop each number n in numbers do:
        if n < low do: low = n end
        if n > high do: high = n end
    end
    return [low, high]
end

[number low, number high] = range_of([4, 2, 8])
constant [str HOST, number PORT] = ["localhost", 8080]
print(low, high, HOST, PORT)
```

```output
2 8 localhost 8080
```

- `[[type] [name], ...] = [value]` is a declaration for each name, by all the rules of section 3.1: every name has its type, a value of another type is `E4-020` at that name, and `any` takes every value. With `constant`
  in front, all of them are constants (section 3.3). A comma after the last name is allowed.
- The value must be a list (`E4-005`) with exactly one item for each name (`E4-025`). To take only the first items of a longer list, take a slice: `[number a, number b] = row[1~2]`.
- The variables are declared from left to right, once the whole value has been worked out. They hold the items themselves, so a list in the list is shared and not copied.
- The names are always new. To store into variables that exist, assign to them one by one.

The same brackets stand in a `loop each`, in place of its variable (section 5.3).

---

## 4. Expressions

### 4.1 Precedence

From the tightest to the loosest binding:

| Level | Operators | Associativity |
| :---: | :--- | :--- |
| 1 | call `f(...)`, index `x[i]`, slice `x[i~j]`, member `x.name` | left |
| 2 | `**` | right |
| 3 | unary `-` | right |
| 4 | `*` `/` `%` | left |
| 5 | `+` `-` | left |
| 6 | `is` `is not` `matches` `isa` `>` `<` `>=` `<=` | left |
| 7 | `!` | right |
| 8 | `and` | left |
| 9 | `or` | left |

Parentheses group. `**` binds tighter than a unary `-` on its left and takes a unary operand on its
right, so `-2 ** 2` is `-4` and `2 ** -1` is `0.5`. Because `!` binds looser than a comparison,
`!x is 3` means `!(x is 3)` and `!text matches p"a"` means `!(text matches p"a")`; because it binds tighter than `and`, `!a and b` means `(!a) and b`.

There is no `==` or `!=`; equality is `is` and `is not` (section 4.4). Comparison does not chain:
`1 < 2 < 3` compares the boolean `true` with `3` and is an error (`E4-005`).

### 4.2 Arithmetic

`*`, `/`, `%`, `**` and unary `-` need numbers. `/` always divides as floating point (`5 / 2` is
`2.5`), and division by zero is an error (`E4-006`). `+` adds two numbers, concatenates two strings, or
joins two lists into a new list. Any other combination, such as `"a" + 1`, is an error (`E4-005`);
convert explicitly with `to_str` or `to_number`.

**A number is always finite.** There is no infinity and no "not a number". A result of `+`, `-`, `*`, `/` or `**` that is too large
for a double, which holds up to about 1.8 × 10<sup>308</sup>, is an error (`E4-025`) at the operator, and so is such a result of a library
function. A result too close to zero becomes `0`.

`%` is the remainder of a division and takes the sign of the divisor: `-7 % 3` is `2` and `7 % -3`
is `-2`, so `x % n` stays from `0` up to `n` for a positive `n`. It is the operator form of
`math_mod`. A remainder by zero is `E4-006`.

`**` raises to a power, is the operator form of `math_pow`, and groups to the right: `2 ** 10` is
`1024`, `9 ** 0.5` is `3` and `2 ** 3 ** 2` is `2 ** 9`. `0 ** -1` is `E4-006`, and a negative base with a
fractional exponent is `E4-025`.

```cuff
print(7 % 3, -7 % 3, 2 ** 10, 2 ** 3 ** 2, -2 ** 2)
```

```output
1 2 1024 512 -4
```

### 4.3 Comparison

`>`, `<`, `>=` and `<=` compare two numbers or two strings. Strings compare by their UTF-8 bytes, so
`"a" < "B"` is false and Hangul sorts in code-point order. Comparing different types is an error
(`E4-005`).

### 4.4 Comparing: `is`, `matches`, `isa`

`a is b` is true when the two values are equal (section 2); `a is not b` is its negation. `is` means the same for every type of value and for
every operand: a string on the right is just a string, never a pattern. Two objects are equal only when they are the same object.

`text matches pattern` is true when the **whole** of `text` fits the pattern. The left side must be a `str` and the right side a `pattern`, otherwise it is an error
(`E4-005`). `matches` is a comparison, so `!` negates it without parentheses. To look for a pattern *inside* a text, use `find`, `match` or `count` (section 4.7).

`value isa ClassName` is true when `value` is an object of that class or of one of its children, and false for any other value, including every value that is not an object. The name must be a class (`E4-031`).

```cuff
str input_text = "Apple"
str code = "AB-1234"
if input_text is "Apple" do:
    print("equal")
end
if input_text matches p"apple"i do:
    print("same word, ignoring case")
end
if code matches p"[up]2-[num]4" do:
    print("code shape matches")
end
if !code matches p"[num]+" do:
    print("not all digits")
end
```

```output
equal
same word, ignoring case
code shape matches
not all digits
```

A syntax error in a pattern literal is reported before the program runs; the rules for a literal that contains `\` are in [patterns](patterns.md).

### 4.5 Logic: `!`, `and`, `or`

`!x` is `true` when `x` is falsy. It applies to a whole comparison to its right.

`a and b` is `true` when both operands are truthy, and `a or b` when at least one is. The operands may
be of any type (section 2 lists what is falsy) and the result is always a `boolean`, never one of the
operands. The right operand is evaluated only when the left one does not already decide the result:
`and` stops at a falsy left operand and `or` at a truthy one, so `x is not 0 and 10 / x > 1` never
divides by zero.

```cuff
number age = 30
if age >= 18 and age < 65 do:
    print("working age")
end
print(age < 18 or age >= 65, !(age > 20) or age is 30)
print(0 and 1 / 0, 7 or 1 / 0)
```

```output
working age
false true
false true
```

### 4.6 Indexing and slicing

Positions are **1-based**; position `0` does not exist (`E4-007`). A negative position counts from
the end: `-1` is the last element.

```cuff
list colors = ["red", "green", "blue", "yellow"]
print(colors[1])        note: red
print(colors[-1])       note: yellow
print(colors[2~3])      note: ["green", "blue"]
```

- `x[i~j]` takes positions `i` through `j`, **both included**, and the bounds may be negative too: `colors[-2~-1]` is the
  last two elements. If `i` is after `j` the result is empty (an empty list or string). A position outside the sequence is an
  error (`E4-008`), and position `0` is an error in a slice as it is anywhere else (`E4-007`).
- A position must be a whole number (`E4-024` otherwise).
- Strings are indexed by **code point**, not by byte, so `"안녕"[1]` is `"안"`. A string cannot be changed in place:
  `text[1] = "x"` is an error (`E4-005`); build a new string with `+` and a slice instead.
- A map is indexed by a string key. A missing key is an error (`E4-009`); assigning to a new key
  creates it.

### 4.7 Patterns and text functions

A pattern is a value of its own. A **pattern literal** is written `p"..."` and is checked for syntax when the program is read; the flags `i` (ignore case) and `m` (lines) may follow the closing quote. A pattern can be kept in a variable of the type `pattern`, and one can be built while the program runs with `pattern(text)` or `pattern(text, flags)` (a syntax error in the text is then raised at that call).

Seven built-in functions work on text and patterns. They need no `use`, and the text is always the first argument:

```cuff
match r = match(text, p"SN-([num]4)-([num]+)")
str first = find(article, p"T-[num]3")
list all = find_all(article, p"T-[num]3")
str masked = replace(raw, p"010-[num]4-", "010-****-")
str cleaned = replace_all(raw, p"[sp]+", " ")
list parts = split(line, p"[,;][sp]*")
number n = count(document, p"apple"i)
```

Each is specified, with its results and its failure values, in [patterns](patterns.md). In short: a failed `match` or `find` yields `empty`; `find_all` yields a list (empty when nothing matched); `count` yields `0`; `replace` changes the first match and `replace_all` every match, and the replacement is used as plain text; `split` keeps empty pieces. A string where a pattern is wanted is an error (`E4-005`) with a hint to write `p"..."` or to use `pattern(text)`.

### 4.8 f-strings

`f"Hello, {name}! 1 + 1 = {1 + 1}"` evaluates each `{expression}` and inserts its display form
(section 2). Write `{{` and `}}` for literal braces. An expression inside braces uses single quotes
for string literals, because a double quote would end the f-string: `f"year {res['year']}"`. Braces inside such a string are
part of it (`f"{braces['}']}"`). A double quote that the expression cannot do without, as in a pattern literal, is written `\"`:
`f"{count(text, p\"[num]\")} digits"`. An error inside the braces is reported at the line of the f-string.

---

## 5. Statements

### 5.1 Places: assignment, `add`, `remove`

An assignment, `add` and `remove` all take a **place**: a spot that holds a value. A place is a name, `self`, or a `.name` (inside a `with` block), followed by any number of `[index]` and `.field` steps:

```text
x          grid[2]          grid[2][3]          player.score          self.items          team[1].tags[2]          .y
```

A slice (`x[1~2]`) and the result of a call (`f()`) are not places.

| Statement | Effect |
| :--- | :--- |
| `[place] = [value]` | Replaces what the place holds. For a list item, that is the element at that position; for a map entry, it sets or creates the key; for a field, it sets the field. A variable and a field keep their declared type (`E4-020`). |
| `[place] += [value]` | Replaces what the place holds with `[place] + ([value])`. `-=`, `*=` and `/=` do the same with their operators. |
| `add [value] to [place]` | Appends to the end of the list the place holds. |
| `remove at [position] from [place]` | Removes the element at that position of the list. |
| `remove [value] from [place]` | Removes the first element of the list that is equal to the value (`E4-015` if there is none); from a map, it deletes the key (a missing key is ignored). |

Every step before the last is only *read*, so these statements change the collection that the place leads to, in place, and every name that refers to it sees the change. What a
constant refuses (`E4-003`) is in section 3.3.

```cuff
list grid = [[1], [2]]
add 5 to grid[1]
grid[2][1] = 9
print(grid)
```

```output
[[1, 5], [9]]
```

**Positions.** A position must exist: `0` is `E4-007` and one past the end is `E4-008`, for an assignment to an element and for `remove at`
alike. A map's entries are set with `[place]["key"] = [value]` and removed by key. `add`, and `remove at`, need a
list (`E4-005` for a map).

**Changing what is there.** `+=`, `-=`, `*=` and `/=` follow the rules of the operators (section 4.2), so `+=` adds a number, or puts a string or a list at the end. What they change must exist: for a missing key of a map
`counts["a"] += 1` is `E4-009`.

```cuff
list orders = [["tea", 2], ["milk", 1]]
number position = 0
func number next() do:
    global position
    position += 1
    return position
end
orders[next()][2] += 10
orders[next()][1] += "!"
orders += [["salt", 4]]
print(orders, position)
```

```output
[["tea", 12], ["milk!", 1], ["salt", 4]] 2
```

- The place is looked up once: what stands in its brackets runs first, one time and from left to right. Then the old value is read, the value on the right is worked out as a whole (`x *= 1 + 1` doubles `x`), and the result is stored.
- It is a statement and gives no value, so it cannot stand inside an expression. There is no `++`, `%=` or `**=`.
- A list is not changed but replaced, as with `xs = xs + [value]`: another name that refers to the old list keeps it. `add` changes the list itself, for every name.

```cuff
list first = [1]
list second = first
first += [2]
add 3 to second
print(first, second)
```

```output
[1, 2] [1, 3]
```

**Position or value.** `remove at` takes a position and `remove` alone takes a value, whatever its type, so removing the number `20` from `[10, 20, 30]` and removing the second element are two different statements:

```cuff
list items = [10, 20, 30, 20]
remove 20 from items
remove at 1 from items
print(items)
```

```output
[30, 20]
```

**Objects.** A field is a place like any other, so `player.score = 10` sets a field, `add item to self.items` appends to a list that a field holds, and `self.grid[2][3] = 0` reaches into it. See [classes](classes.md).

### 5.2 Conditionals

```cuff
if [condition] do:
    ...
else if [condition] do:
    ...
else do:
    ...
end
```

Conditions are truthy/falsy (section 2). A variable declared in a branch belongs to the enclosing
scope (section 7).

### 5.3 Loops

```cuff
loop repeat number i = 1 ~ 10 do:
    print(i)
end

loop repeat number i = 1 ~ 10 by 3 do:
    print(i)
end

loop while [condition] do:
    ...
end

loop each [type] item in [collection] do:
    ...
end

loop each [[type] first, [type] second] in [collection] do:
    ...
end
```

- `loop repeat [type] [var] = [start] ~ [end]` runs the body once for each whole number from `start` to
  `end` inclusive, counting **down** when `start` is greater. `by [step]` after the range counts in steps, and says which way to count: up when the step is positive, down when it is negative.
  `1 ~ 10 by 3` is 1, 4, 7 and 10; `10 ~ 1 by -4` is 10, 6 and 2. The end is part of the range, but the steps may pass over it.
- The start, the end and the step are worked out once, in this order, before the first pass. All three must be whole numbers (`E4-024`), no further from 0 than 2<sup>53</sup>, and the step cannot be `0` (`E4-025`). The type must accept numbers
  (`number` or `any`), which is checked once, before the first pass (`E4-020`).
- **A range without a step is never empty**: `1 ~ 1` runs once, and `1 ~ 0` runs **twice**, with `i` equal to `1` and then `0`, because the loop counts down. **A range with a step is empty** when the step leads away from
  the end, and the body then does not run: `1 ~ 0 by 1`. That is what a loop over the positions of a list needs, since the list may be empty. (To visit the elements themselves, `loop each` is shorter.)

  ```cuff
  list items = []
  loop repeat number i = 1 ~ length(items) by 1 do:
      print(i, items[i])
  end
  loop repeat number i = 0 ~ 100 by 25 do:
      print(i)
  end
  ```

  ```output
  0
  25
  50
  75
  100
  ```

- `loop while` re-tests its condition before every pass.
- `loop each [type] [var] in [collection]` runs the body once for each element of a list, each key of a map (in the order the keys were added, so `str` or `any`) or each character of a string (a code point, so `str` or `any`). The type is checked against every element as it is taken (`E4-020`). Anything else than a list, a map or a string is an error (`E4-005`). An empty collection runs the body no times. The loop visits what the collection held when it started, so adding to the list inside the body does not make the loop longer.
- `loop each` with names in brackets takes each element apart, as the declaration of section 3.4 does: every element must be a list with one item for each name. Over a map, two names take the key and its value, without a list between them. The
  loop visits the keys and values that the map held when it started. Any other number of names is an error for a map (`E4-025`), also when it is empty, and a string cannot be taken apart (`E4-005`).

  ```cuff
  loop each [str name, number score] in [["Ann", 90], ["Bob", 72]] do:
      print(name, score)
  end
  map stock = {"tea": 3, "milk": 0}
  loop each [str item, number count] in stock do:
      if count is 0 do: stock[item] = 10 end
  end
  print(stock)
  ```

  ```output
  Ann 90
  Bob 72
  {"tea": 3, "milk": 10}
  ```

- `stop` ends the **nearest enclosing** loop only, and `skip` ends the current pass of the nearest enclosing loop and goes on with the next one. Outside a loop either is an error (`E4-023`).
- A loop does not open a scope: its variables and anything declared in the body remain visible after the
  loop, holding their last values. A loop with no pass at all (over an empty collection, or a range with a step that is empty) declares nothing.

```cuff
loop each str word in ["a", "", "b"] do:
    if word is "" do:
        skip
    end
    print(word)
end
```

```output
a
b
```

### 5.4 Printing and input

`print(a, b, ...)` writes its arguments separated by spaces and ends the line; a `str` argument is
written as is and anything else in its display form. `print()` with no arguments writes an empty line,
and an empty string argument still contributes its separator (`print("x", "", "y")` writes `x  y`).
`print` gives `empty`.

`input()` or `input(prompt)` writes the optional prompt (which must be a `str`), reads one line and returns it as a `str`, without
its line ending: a line feed, or a carriage return and a line feed, so a program reads the same text from a file written on any
platform. A UTF-8 byte order mark at the start of the first line it reads is dropped, as one at the start of a program is: Notepad
can save a file with one, and Windows PowerShell 5.1 can put one before what it pipes to a program. A last line without an ending
is returned as it is. At the end of the input it returns the empty string, so a loop that
reads until a blank line also stops at the end of a file. A line longer than the [string limit](limits.md) is `E4-026`; it is
read a piece at a time and refused once it passes the limit, so a large file with no line breaks piped in is never held in
memory whole.

### 5.5 Classes, `with` and `fail`

A **class** groups values (fields) and functions (methods) under one name, and an object made from it carries its own values:

```cuff
class Counter do:
    number count = 0

    func bump() do:
        self.count += 1
    end
end

Counter c = Counter()
c.bump()
print(c.count)
```

```output
1
```

- `class Name extends Parent do: ... end` declares a class at the top level of a file. The body holds fields (`[private] [constant] [type] [name] = [value]`) and methods (`func`, optionally `async`, `pure` or `private`).
- `Name(arguments)` makes an object; the method `init` receives the arguments. `object.field` and `object.method(arguments)` use an object, and `self` and `super` are available inside methods.
- `with [object] do: ... end` lets a block use the object's members by their plain names.
- `fail [value]` raises an error, and `or_else as [type] [name]` catches the errors of that type as objects (section 8.3).

[Classes and objects](classes.md) is the full reference; the [guide](../guide/classes-and-objects.md) teaches it step by step.

---

## 6. Functions

### 6.1 Declaring and calling

```cuff
func greet(str name) do:
    print(f"Hello, {name}!")
end

func number add_numbers(number a, number b) do:
    return a + b
end

greet("Ann")
number total = add_numbers(2, 3)
```

- A function is declared with `func [name]([parameters]) do:` followed by an indented body and
  `end`, or on one line: `func twice(number x) do: return x * 2 end`. The type of what it returns may stand before the name:
  `func number twice(number x) do:` (section 6.3).
- Functions are declared at the top level of a program or module (or in a block of it, or with an `or_else` behind it: such a function exists once its
  declaration has run). Declaring one inside another function or a method is an error (`E4-018`).
- A call is `name(arguments)`. It is a statement on its own line or an expression. It does not use
  `do:`. Calling a name that is not defined is an error (`E4-002`).
- Declarations are **hoisted**: a function may be called above the line that declares it. Two functions of one
  name at the top level of a program are a syntax error (`E2-010`), also when one of them is in a later text that the same
  engine runs (a later entry in the shell). (A module may bring in a function of a name the program has: from the `use`
  on, that is the one calls reach.)
- The number of arguments must be at least the number of parameters without a default and at most the number of parameters (`E4-010`). There are no variadic parameters.
- A function that has the same name as a built-in function replaces it for the whole program.
- Functions are not values. They cannot be stored in a variable, passed, returned or compared, and
  there are no closures.
- Calls may nest only so deep (see [limits](limits.md)), which makes unbounded recursion an error (`E4-017`).

### 6.2 Parameters and their types

A parameter is written `[type] [name]`, and may end with `= [default]`. The types are `any`, `number`, `str`, `boolean`, `list`, `map`,
`match`, `pattern`, `object`, `empty` and the name of a class, and every parameter has one: `any` takes a value of any type. A parameter is a variable of its function and keeps its type, so an
assignment to it is checked like any other (`E4-020`).

A parameter checks its argument at the call: a value of another type is an error on the calling
line (`E4-030`). `empty` is accepted only by `any` and `empty`.

**Default values.** A parameter written `[type] [name] = [value]` is optional. The parameters without a default come first (a syntax error otherwise). The default is worked out **each time** the function is called and
without that argument, in the scope of the function, so it can use the parameters before it but not a global variable. A default is checked against the parameter's type when it is used, like an argument (`E4-030`).

```cuff
func greet(str name, str greeting = "Hello") do:
    return f"{greeting}, {name}!"
end

print(greet("Ann"))
print(greet("Bob", "Hi"))
```

```output
Hello, Ann!
Hi, Bob!
```

### 6.3 Returning values

- `return [value]` ends the call and gives that value to the caller. A bare `return` ends the call and gives `empty`, and so does a body that ends without a `return`.
- A function gives one value. To give several, return a list and take it apart where it is used ([section 3.4](#34-several-variables-from-one-list)), or return a map.
- **Return type.** `func [type] [name]([parameters]) do:` says what the function gives, in the words of any other declaration: the type and then the name. Without a type, or with `any`, it may give every value.
  With one, each `return` is checked, and a value that does not fit is an error at that value (`E4-045`). So is ending without a value, by a bare `return` or at the end of the body, unless the type is `empty`: that is the type of a function that
  gives nothing. A class accepts the objects of its children.
- What an `async` function declares is the type of its result, which `await` gives; the call itself gives a `Task` (section 6.5). The method `init` has no return type, since its call gives the object.
- Outside any function a bare `return` is an error (`E4-022`), and `return [value]` is `E4-016`.

```cuff
func number area(number width, number height = 1) do:
    return width * height
end

func str describe(number size) do:
    if size > 10 do:
        return "large"
    end
    return "small"
end

print(describe(area(3, 4)), describe(area(5)))
```

```output
large small
```

### 6.4 Modifiers

```text
[async] [pure] func [type] [name]([parameters]) do:
```

`async` and `pure` are independent and may appear in either order, each at most once. In a class, `private` may come first (see [classes](classes.md)).

### 6.5 Asynchronous functions and tasks

A call of an `async` function can run as a **task**: a call that goes on by itself while the code that made it
continues. One thing runs at a time. A task runs until it waits or ends, and then the next one that can go on runs;
nothing is interrupted, and no threads are involved.

- `await f(...)` runs the function to its end right there and gives its value, as a call of any function does.
- `f(...)` **without** `await` starts a task and gives a `Task` value at once. The task does not run yet: it runs
  when the code that is running waits, or reaches the end of the program. Tasks that can go on run in the order in
  which they started, or began to wait.
- `await t`, where `t` is a `Task`, waits until that task has finished and gives its result. A task's result can be
  awaited any number of times. A task that ended in an error raises that error at each `await` of it, where an
  `or_else` can catch it.
- `t.done()` (or `task_done(t)`) is `true` once the task has finished, with a result or an error.
- Waiting lets the other tasks run: `await` of a task that has not finished, and the library functions that wait,
  `time_sleep` ([time](dlc/time.md)) and the requests of [network](dlc/network.md). Waits overlap, so ten requests made
  by ten tasks take about as long as the slowest of them.
- A call written as a statement of its own (`notify("A")`) starts a task whose value nothing keeps. An error in such a
  task ends the program. So does an error in a task whose `Task` is never awaited, when the program reaches its end.
  An error that no `or_else` may catch (a limit, section 11.3) ends the program wherever it happens.
- The program has ended when its last line has run and every task has finished.
- Tasks that all wait for each other can never go on: that is `E4-043`, raised where the program waits. A task cannot
  wait for itself (`E4-043`).
- `await` of something that is neither a `Task` nor a call of an `async` function, and `await` of a call of a
  function that is not `async`, are `E4-019`.
- `Task` is a built-in class. A program cannot make one with `Task()`, extend it or declare a class of that name.
- There may only be so many tasks, and so many waiting at once (see [limits](limits.md); `E4-026`). A time limit
  ends a program that is waiting, too (`E6-002`).

```cuff
use DLC:time

async func brew(str drink, number seconds) do:
    time_sleep(seconds)
    return drink + " is ready"
end

Task tea = brew("tea", 0.2)
Task coffee = brew("coffee", 0.1)
print(tea.done())
print(await coffee)
print(await tea)
```

```output
false
coffee is ready
tea is ready
```

The two waits overlap: the program takes about 0.2 seconds, not 0.3.

### 6.6 Pure functions

A `pure` function may use its parameters, its own locals and the built-in and library functions. It
cannot touch global state:

- Reading, changing or bridging (`global x`) a global variable raises
  `PureFunctionGlobalAccess` (`E4-027`).
- Calling a user function that is not itself `pure` raises `PureFunctionImpureCall` (`E4-029`). A pure
  function may call itself and other pure functions.
- A pure method may read the fields of `self` and call other pure methods, but changing a field raises `PureFunctionFieldWrite` (`E4-041`).
- It can make an object of a class without an `init`, and it can raise an error in both ways, `fail "text"` and `fail Error("text")`. An `init` of the program's own that is not `pure` is `E4-029`, like any other function.

The second rule is what keeps a pure function pure: otherwise a pure function could reach a global by
calling an ordinary helper. To lift these restrictions, remove the `pure` keyword.

```cuff
use DLC:math
pure func hypotenuse(number a, number b) do:
    return math_sqrt(math_pow(a, 2) + math_pow(b, 2))
end
print(hypotenuse(3, 4))   note: 5
```

---

## 7. Scope

CuffScript scopes by **function**, as Python does, with one deliberate difference: a function does not
see global variables unless it asks for them.

1. **Global scope** holds what the top level of a program declares.
2. **Function scope** is created on each call. It holds the parameters, every name the body declares
   (including inside `if` and `loop` bodies), and the names the body *bridges*.
3. **`if` and `loop` bodies do not create a scope.** A name declared inside one stays visible in the
   enclosing scope after the block, and the loop variable of `loop repeat` keeps its last value.
4. **An `or_else` handler runs in its own scope.** A new name declared in it is local to the handler,
   and so is the name given by `or_else as`; an existing name can still be assigned.
5. **A `with` block has a scope of its own.** A name declared in it is gone after the block's `end` (see [classes](classes.md#the-with-block)).
   A method of a class sees its own locals and parameters like any function, plus `self`.

### 7.1 Reaching a global from a function

A function sees its own locals and parameters and **nothing else** from outside itself: no global
variable, not even a constant, and no local of its caller. To use a global, bridge it:

```cuff
number visits = 0
constant number STEP = 5

func record() do:
    global visits     note: from here on, `visits` is the global
    global STEP       note: constants are bridged the same way
    visits += STEP
end

func peek() do:
    print(visits)               note: error (E4-001): `visits` is not visible here
end

record()
print(visits)                   note: 5
```

- `global [name]` (or `global [a], [b]` for several names) is valid only inside a function body (`E4-021` elsewhere). It applies from
  that statement to the end of that call, to every block inside the function, and only to that call.
- After bridging, reading the name, assigning to it, and the collection statements (`add`, `remove`,
  `x[i] = ...`) all act on the global itself.
- A name declared in the function is a new local that **takes precedence** over a bridge of
  the same name. Declaring a name that also exists globally never touches the global.
- If no global of that name exists, bridging it has no effect and using the name is an error
  (`E4-001`).
- Using an unbridged global is reported as undefined, with a hint that names the bridge.
- A `pure` function can neither bridge nor see globals (section 6.6).

### 7.2 Modules

Every module has a top level of its own. In a function of a module, `global` names a variable of that module, whoever calls the function and also
while the module is still being loaded; it never reaches the variables of the program or of another module.

The file that uses a module reads a variable of it as `module.name`, in a function without `global` (section 9.2).

---

## 8. Errors and `or_else`

### 8.1 What an error report contains

```text
ERROR: [E4-006] Runtime Error at line 3, column 9
  |
3 | print(a / b)
  |         ^ division by zero
```

The tag has the form `E<category>-<nnn>`. The report gives the line and column (counted in characters, not bytes), the
numbered source line with `^` marks under the place that went wrong and the message beside them, and for some errors a
`hint:` after a blank line. A program that ends with an error exits with a non-zero status.

A message that quotes a value of the program, such as a key that is not in a map or a text that is not a number, quotes at
most its first 100 characters; a longer one is cut to 97 and `...`, so a message does not grow with the data. The same
holds for `Error.message`.

| Category | Meaning | Caught by `or_else` |
| :--- | :--- | :---: |
| `E1-xxx` | Tokenization | no |
| `E2-xxx` | Syntax | no |
| `E3-0xx` | Pattern syntax | no |
| `E3-1xx` | Pattern matching at run time | yes |
| `E4-xxx` | Run time | yes |
| `E5-xxx` | Modules and libraries | yes |
| `E7-xxx` | Program errors, raised with `fail` | yes |
| `E6-xxx` | Resource limits (steps, time, memory) | no |
| `E9-xxx` | Internal | no |

In practice, malformed source found while tokenizing *or* parsing — a stray character, a space before
a colon, an unterminated string, a missing `end`, bad indentation — is reported as `E2-001 Syntax
Error`, and the message says what is wrong. The [error catalogue](errors.md) lists every
code, and marks those the engine defines but does not currently raise.

### 8.2 Recovering with `or_else`

An `or_else` handler goes after a statement, on the same line as its last token or after the `end` of a
block:

```cuff
number quantity = to_number("abc") or_else do:
    print("Not a number; using 1.")
    quantity = 1
end

loop repeat number i = 1 ~ 3 do:
    print(10 / (i - 2)) or_else do:
        print("skipped a division by zero")
    end
end
```

`or_else as [type] [name] do:` also gives the handler the error as a value (section 8.3).

**Semantics**

1. The statement runs. If it finishes, the handler is skipped.
2. If it raises a *catchable* error (the last column of the table above), the handler runs in its own
   scope (section 7) and the program continues after it.
3. Whatever the statement did before the error stays done: changes to variables, output already
   printed and calls already made are not undone.
4. If the failed statement was a declaration, its name is bound to `empty` before the handler runs, so
   the handler can assign it. The variable keeps its declared type, and an assignment is checked against it; if the handler does not assign it,
   it holds `empty`, which is the one case where a variable holds a value that its type does not accept. Of names in brackets, all are bound to `empty`.
5. `or_else as [type] [name]` runs the handler for the errors of that type only. Any other error goes on as if the `or_else` were not there, with its own code, place and backtrace (section 8.3).
6. An error raised **inside** the handler is not caught by the same `or_else`.
7. `return` inside a handler returns from the enclosing function, and `stop` ends the enclosing loop.
8. Errors that are not catchable (resource limits, internal errors, and syntax errors in a pattern) always end the program.

`or_else` guards the one statement it follows; to guard several, put them in a function and guard the
call. It does not guard a task that the statement starts: a task's error is raised where the task is awaited, and an `or_else`
around that `await` catches it (section 6.5).

### 8.3 Error objects and `fail`

`or_else as [type] [name] do:` runs the handler with the error in a variable. The type says which errors it takes: `Error`, `object` and `any` take every error, and a class that extends `Error` takes those of that class and its children. An error it does not take goes on to the next `or_else` around it, or out of the function. Every error a handler can catch arrives as an object of the built-in class `Error`, with the fields `message`, `code`, `line`, `column`, `hint` and `backtrace` (the calls it came out of: see [backtraces](../guide/errors-and-debugging.md#backtraces)).

`fail [value]` raises an error from the program. The value is an `Error` object, or a string, which becomes `Error(string)`; its code is `E7-001`. A class of your own may extend `Error` to carry more. Inside a handler, `fail [name]` raises the same error again: the same object, reported where it was raised first and with every call it has come through. Once its message has been changed, it is reported as a new error at the `fail`.

```cuff
func divide(number a, number b) do:
    if b is 0 do:
        fail "cannot divide by zero"
    end
    return a / b
end

print(divide(6, 3))
print(divide(1, 0)) or_else as Error err do:
    print(f"{err.code}: {err.message}")
end
```

```output
2
E7-001: cannot divide by zero
```

The fields, the classes that extend `Error` and the rules for catching one kind of error are in [classes](classes.md#errors-are-objects).

---

## 9. Modules and libraries

### 9.1 Libraries (`DLC`)

The built-in library packages are called DLCs. `use DLC:[name]` makes a library's functions available
from that line on:

```cuff
use DLC:math
use DLC:string, DLC:list, DLC:json    note: several on one line, comma-separated
```

- Every entry in a list needs its own `DLC:` prefix, and a `use` statement stays on one line.
- Loading a library twice is harmless. An unknown library is an error (`E5-004`) whose hint lists the
  available ones.
- The libraries are listed in the [library reference](dlc/README.md).

### 9.2 Your own modules (`use ... from ...`)

```cuff
use greetings from ./lib
```

loads the file `./lib/greetings.cuff`. Written like this, the path ends at the first space and is made of English letters, digits,
`_`, `-`, `.` and `/`. A folder with any other sign in its name, or one that begins with a digit that a letter follows, as `2x` does, is written in quotes, as a `str` literal:

```cuff
use greetings from "./my lib"
```

Either way the separator is `/` on every system, and a backslash is `E2-001`. An `or_else` may follow, as after any statement.

- The path is relative to the directory of the running script and must stay inside it, or inside the
  directory the host configured as the root. An absolute path or one that escapes is an error
  (`E5-006`). A missing file is `E5-001`, and a file that fails to parse is `E5-002`.
- The module's code runs once, at the first `use`. Later `use` statements for it, including circular
  ones, do nothing. A module that ends with an error has not been loaded, and the next `use` runs it again: its functions
  and classes, and those of another module with the same names, then replace the ones that were declared before it failed.
- Its functions and classes become available to the whole program. Its top-level variables stay its own (section 7.2).
- `greetings.NAME` reads a top-level variable of the module, anywhere in the file that has the `use`. Before the `use` has run, and for a name that the module does not have,
  it is `E4-001`; in a `pure` function it is `E4-027`.
- It can only be read: as the start of a place that is assigned to, or that `add` or `remove` changes, it is `E2-007`.
- In a `with` block it is the field `NAME` of the member `greetings` when an object around it has such a member, for reading and for writing.
- It is `E2-011` when the same function, or the same top level, has a variable with the name of the module anywhere, one that `global` names included. Two modules of one name in one file: reading
  a variable by that name is `E4-001`.
- The file of the program can be used from a module too. It is not run again, and its variables are read in the same way.
- A call has no prefix. `greetings.greet()` calls a method of a variable `greetings`.
- Modules may load modules; the nesting is limited (see [limits](limits.md); `E5-007`).

---

## 10. Built-in functions and libraries

### 10.1 Rules shared by all library functions

- A function checks its arguments before it runs: the wrong number of arguments is `E4-010`, a wrong
  type `E4-005`, and a value outside what the function accepts `E4-025` (or `E4-006` for a division by
  zero).
- Functions return new values and never modify their arguments. Lists and maps passed in come back
  unchanged.
- Strings are measured and indexed in characters (code points).

### 10.2 Always available

| Function | Result |
| :--- | :--- |
| `print(...)`, `input([prompt])` | See section 5.4. |
| `print_error(...)` | `print`, to standard error. |
| `args()` | The arguments the program was given (`cuffc script.cuff a b`), as a list of `str`. |
| `exit()`, `exit(status)` | Ends the program at once with a status from 0 to 255 (0 when left out). It is not an error: no `or_else` stops it, and tasks still waiting do not finish. |
| `assert(condition)`, `assert(condition, message)` | `E7-002`, with the message or "assertion failed", when the condition is false. |
| `type_of(x)` | The type name: `"number"`, `"str"`, `"boolean"`, `"list"`, `"map"`, `"match"`, `"pattern"` or `"empty"`; for an object, the name of its class. |
| `to_number(x)` | A number is returned as it is; `true` and `false` give `1` and `0`; a string is read as plain decimal text (`E4-025` for any other text, [exactly which is listed here](dlc/convert.md#what-to_number-accepts)). Any other type is `E4-005`. |
| `to_str(x)` | The display form of any value (section 2). |
| `to_boolean(x)` | The truthiness of any value (section 2). |
| `copy(x)` | A new list, map or object with the same elements or fields (a shallow copy). Any other value is `E4-005`. |
| `task_done(t)` | Whether a task has finished (section 6.5); `t.done()` is the same. Any other value is `E4-005`. |
| `pattern(text)`, `pattern(text, flags)` | A pattern made from text while the program runs; `flags` is a string of `i` and `m`. A syntax error in the text is `E3-0xx`. |
| `find`, `find_all`, `match`, `replace`, `replace_all`, `split`, `count` | Text functions that take the text first and a pattern second (section 4.7, [patterns](patterns.md)). |

### 10.3 `length`, `contains`, `index_of`

These three are always available, like the functions of section 10.2.

| Function | Result |
| :--- | :--- |
| `length(x)` | Characters of a string, elements of a list, keys of a map. Any other type is `E4-005`. |
| `contains(x, v)` | Whether a string contains the substring `v`, a list contains an element equal to `v`, or a map has the key `v`. For a string or a map `v` must be a `str` (`E4-005`). |
| `index_of(x, v)` | The 1-based position of the first occurrence of `v` in a string (counted in characters) or list, or `empty` if there is none. A map is `E4-005`. |

### 10.4 Method calls on built-in values

A function that takes the value it works on as its first argument can also be written as a method of that value: `value.name(other arguments)` runs the function with `value` as its first argument. The functions that are always available and those of `DLC:string`, `DLC:list`, `DLC:map`, `DLC:math` and `DLC:json` have such methods.

```cuff
use DLC:string, DLC:list
str title = "  hello  "
print(title.trim().upper())
print([3, 1, 2].sort(), "a,b".split(p","), [1, 2, 3].length())
```

```output
HELLO
[1, 2, 3] ["a", "b"] 3
```

- The method name is the function name without its library prefix: `str_upper(s)` is `s.upper()`, `list_sort(xs)` is `xs.sort()`, `map_keys(m)` is `m.keys()`, `math_round(x, d)` is `x.round(d)`. `length`, `contains` and `index_of` keep their names, and the conversions are `x.to_str()`, `x.to_number()`, `x.to_boolean()` and `x.to_json()`.
- The text functions are methods too (`text.find(p"[num]+")`), `copy` is a method of lists, maps and objects, and `type_of` of every value.
- A method needs the library of its function, loaded with `use DLC:...`, just as the function does. Without it the call is `E4-033` and the hint names the library.
- A function with no such value (`math_min`, `list_range`) is not a method, and neither is a function of any other library (`random_*`, `csv_*`, `hash_*`, `path_*`, `file_*` and so on).
- The function form always works as well. The [function index](functions.md) lists both forms.

### 10.5 Library reference

Each library has its own page in the [library reference](dlc/README.md), and
[all functions](functions.md) are indexed in one place. Names follow `library_verb`.

A host can switch `DLC:network` and `DLC:filesystem` off. A library reaches files only inside the sandbox described in
[section 9.2](#92-your-own-modules-use--from-) and in the folders that the host adds to it (`--allow-read`, `--allow-write`). Both act on the outside world and are described together with their
risks in [Running untrusted scripts](../guide/untrusted-scripts.md); [the rules for libraries](dlc/README.md#libraries-that-reach-outside-the-program) say what a switched-off library does.

---

## 11. Running programs

### 11.1 Command line

`cuffc` runs a script and `cuffsh` is the interactive shell; both take the same engine options. A program
that embeds the engine sets the same choices through `Engine::Options`. See [`cuffc`](cuffc.md) and
[`cuffsh`](cuffsh.md) for every option.

### 11.2 The check before a run

A program is looked through before it starts, and one with a mistake that is certain, such as a name that nothing declares or a value of the wrong type, does not run. [The check before a run](check.md) says what is reported, what is left to the run, and how to switch it off.

### 11.3 Limits

The engine bounds nesting, recursion, sizes and the work a pattern may do, and reports exceeding a
bound as an ordinary error. The values, and the error each one raises, are in [limits](limits.md); the
execution budgets `--max-steps` and `--timeout` are off unless set (`E6-001`, `E6-002`).

---

## Appendix A: A complete program

A program that counts the words of a text and prints the three most common ones. It uses text patterns, a map, loops and the
`list` and `map` libraries; it is `examples/16_word_frequency.cuff`, and the [examples](../../examples/README.md) cover the rest of the language.

```cuff
note: Count how often each word occurs in a text and print the three most common ones.
use DLC:string
use DLC:list
use DLC:map

str text = "The quick brown fox jumps over the lazy dog. The dog sleeps; the fox runs."

note: find_all gives every run of letters; upper case makes "The" and "the" the same word.
list words = find_all(str_upper(text), p"[let]+")
print(f"{length(words)} words, {length(list_unique(words))} different")

map counts = {}
loop each str word in words do:
    if map_has_key(counts, word) do:
        counts[word] += 1
    else do:
        counts[word] = 1
    end
end

note: Sort the [word, count] pairs by the count, the most frequent first. Words that are as frequent stay in alphabetical order.
list ranking = map_entries(counts).sort_by(1).reverse().sort_by(2).reverse()
loop repeat number rank = 1 ~ 3 do:
    print(f"{rank}. {ranking[rank][1]} ({ranking[rank][2]})")
end
```

```output
15 words, 10 different
1. THE (4)
2. DOG (2)
3. FOX (2)
```

---

## Appendix B: Error catalogue

Every error code, what it means and whether `or_else` can catch it is in the [error catalogue](errors.md).
