# `DLC:string`

```cuff
use DLC:string
```

Text functions. A string is a sequence of Unicode characters (code points): `length("한글")` is 2, and positions and lengths in
every function below are counted in characters, never bytes. Functions return new strings; a string is never changed in
place. An argument of the wrong type is `E4-005` and the wrong number of arguments is `E4-010`.

## Functions

| Function | Result |
| :--- | :--- |
| `str_upper(s)`, `str_lower(s)` | The string in upper or lower case; see [case conversion](#case-conversion). |
| `str_trim(s)`, `str_trim_start(s)`, `str_trim_end(s)` | The string without surrounding white space on both sides, the start, or the end. White space here is exactly space, tab, CR and LF; a form feed or a non-breaking space is not trimmed. |
| `str_starts_with(s, prefix)`, `str_ends_with(s, suffix)` | Whether the string begins or ends with the given text. The empty string is a prefix and a suffix of everything. |
| `str_repeat(s, n)` | The string repeated `n` times. `n` must be a whole number of 0 or more (`E4-025`), and a result longer than the [string limit](../limits.md) is `E4-026`. |
| `str_pad_left(s, width [, fill])`, `str_pad_right(s, width [, fill])` | The string padded on the left or the right with `fill` until it is `width` characters long. `fill` is exactly one character and defaults to a space (`E4-025` otherwise). A string that is already `width` characters or longer comes back unchanged; a string is never shortened. |
| `str_char_code(s)` | The code point of the first character. An empty string is `E4-025`. |
| `str_from_char_code(n)` | The character with code point `n`, from 0 to 1114111, excluding the surrogate range (`E4-025`). |

`length`, `contains` and `index_of` are [built in](../builtins.md#length-contains-and-index_of): they need no `use`. On a string,
`length` counts characters, `contains(x, v)` tells whether `v` (a string) occurs in `x`, where an empty `v` is always found, and
`index_of(x, v)` is the 1-based position, in characters, of the first `v`, or `empty`; an empty `v` is found at position `1`.

```cuff
use DLC:string
str name = "  Cuff Script  "
print(length(name), length(str_trim(name)))
print(str_upper("cuff"), str_lower("SCRIPT"), str_repeat("ab", 3))
print(str_pad_left("7", 3, "0"), str_pad_right("ab", 4, ".") + "|")
print(index_of("hello", "l"), contains("hello", "ell"), index_of("hello", "z"))
print(str_char_code("A"), str_from_char_code(97))
```

```output
15 11
CUFF script ababab
007 ab..|
3 true empty
65 a
```

## Case conversion

`str_upper` and `str_lower` convert the letters of every script that has two cases, one character to one character, as Unicode 17
maps them: Latin with all its accents (`é`, `ő`, `ế`), Greek, Cyrillic, Armenian, Georgian, Cherokee and the others. A character
without another case, such as a digit, a Hangul syllable or an emoji, stays as it is.

- There is no locale. `str_upper("i")` is `I` everywhere, and the Turkish `ı` and `İ` become `I` and `i`.
- Nothing changes the length of the text: `ß` has no capital of one character, so `str_upper("straße")` keeps it.
- Some letters share a capital with another, and `str_lower(str_upper(s))` gives the other back: the final `ς` becomes `Σ` and then
  `σ`, `ı` becomes `I` and then `i`, and the micro sign `µ` becomes the Greek `Μ` and then `μ`.

```cuff
use DLC:string
print(str_upper("héllo ñ ж α"), str_lower("HÉLLO Ñ Ж Α"))
print(str_upper("đường ողջույն ışık"), str_lower("İZMİR"))
print(str_upper("straße"))
```

```output
HÉLLO Ñ Ж Α héllo ñ ж α
ĐƯỜNG ՈՂՋՈՒՅՆ IŞIK izmir
STRAßE
```

To test a text against a known word ignoring case, use the `i` flag of a pattern (`name matches p"yes"i`, see [pattern flags](../patterns.md#28-the-flags-system)) rather than converting both sides.

## Characters, not bytes

```cuff
use DLC:string
str word = "안녕"
print(length(word), word[2], str_char_code(word), str_from_char_code(128512))
```

```output
2 녕 50504 😀
```

A character here is one code point. A letter drawn from several code points, such as `e` followed by a combining accent, counts as
two characters. There are no `\u` escapes in a string literal; write the character itself, or build it with
`str_from_char_code`.

## Trimming and padding

```cuff
use DLC:string
print(str_trim("\t x \n") + "|", str_trim_start("  x ") + "|", str_trim_end("  x ") + "|")
print(str_pad_left("abc", 2) + "|", str_pad_left("é", 3, "*"))
```

```output
x| x |   x|
abc| **é
```

## Errors

```cuff error E4-025
use DLC:string
print(str_pad_left("7", 3, "ab"))
```

For searching by shape rather than by exact text, see [patterns](../patterns.md).
