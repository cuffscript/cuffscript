# `DLC:pack`

```cuff
use DLC:pack
```

Numbers and bytes laid out the way binary formats lay them out: the headers of BMP, WAV, PNG and ZIP files, network messages, the
records a C program writes with `fwrite`. A **format** lists the fields in order, and each field says how many bytes it takes,
what kind of value it holds and, if it is wider than one byte, in which byte order, so a format gives the same bytes on every
machine. Like [`DLC:hash`](hash.md), the library works on **bytes**: data is a `str` that holds them (as [`file_read`](filesystem.md)
gives them) or a list of whole numbers from 0 to 255, and what it writes is a `str` of bytes, which `file_write` writes as it is and
`hash_hex_encode` shows as hexadecimal.

## Functions

| Function | Result |
| :--- | :--- |
| `pack_encode(format, values)` | The bytes of the values laid out by the format, as a `str`. When the format is one field, `values` is that field's value; when it is a list, `values` is a list with one value for each field that takes one, in order. |
| `pack_decode(format, data [, position])` | The values the format reads from `data`, starting at byte `position` (counted from 1; the first byte when left out): the value itself when the format is one field, a list with one value for each field that has one when it is a list. The bytes after the format are not read, so a header can be read from the start of a whole file. |
| `pack_size(format)` | How many bytes the format takes. |
| `pack_length(data)` | How many bytes `data` holds. [`length`](../builtins.md) counts the characters of a `str`, which is not the same number for bytes that are not ASCII text. |

A format is a `str` naming one field, or a list of such names. An empty list is a format of no fields: it writes no bytes and reads
an empty list.

## Fields

| Field | Bytes | Value |
| :--- | ---: | :--- |
| `u8`, `i8` | 1 | A whole number from 0 to 255; from -128 to 127. |
| `u16le`, `u16be`, `i16le`, `i16be` | 2 | From 0 to 65,535; from -32,768 to 32,767. |
| `u32le`, `u32be`, `i32le`, `i32be` | 4 | From 0 to 4,294,967,295; from -2,147,483,648 to 2,147,483,647. |
| `u64le`, `u64be`, `i64le`, `i64be` | 8 | From 0 to 2<sup>53</sup>; from -2<sup>53</sup> to 2<sup>53</sup>. See [64-bit fields](#64-bit-fields). |
| `f32le`, `f32be` | 4 | An IEEE 754 single-precision float: the number is rounded to the nearest one, and may not be more than about 3.4 × 10<sup>38</sup> in size. |
| `f64le`, `f64be` | 8 | An IEEE 754 double-precision float: the number exactly, since it is what every `number` is. |
| `bytesN` | N | Exactly N bytes, given as a `str` or a list of bytes, and read as a `str`. |
| `strN` | N | Text of at most N bytes, followed by zero bytes up to N, as a C program keeps a name in a `char` array. Reading stops at the first zero byte. |
| `padN` | N | No value: N zero bytes are written, and N bytes are skipped when reading. |

`u` is unsigned, `i` signed (two's complement), `f` a float. The ending is the byte order: `le` is little-endian, the least
significant byte first, which is the order of x86 processors and of ARM ones as they are almost always run, and what the formats
that come from DOS and Windows store (BMP, WAV, ZIP); `be` is
big-endian, the most significant byte first, which is the "network byte order" of IP, TCP and DNS and what PNG and JPEG store. There
is no field in the machine's own order: a program that wrote one would give different bytes on different machines. In `bytesN`,
`strN` and `padN`, N is a whole number from 1 to the [string limit](../limits.md), written in decimal (`bytes16`).

```cuff
use DLC:pack
use DLC:hash
list header = ["bytes4", "u32le", "u16le", "pad2"]
str bytes = pack_encode(header, ["DATA", 1000, 7])
print(hash_hex_encode(bytes), pack_size(header), pack_length(bytes))
print(pack_decode(header, bytes))
print(pack_decode("u16le", bytes, 9), pack_decode("u16be", bytes, 9))
print(pack_decode("f32le", pack_encode("f32le", 0.1)), pack_decode("str8", pack_encode("str8", "cuff")))
```

```output
44415441e803000007000000 12 12
["DATA", 1000, 7]
7 1792
0.100000001490116 cuff
```

The same two bytes are 7 read little-endian and 1792 (7 × 256) read big-endian, and 0.1 comes back from a 32-bit float as the
nearest number a float can hold. [`examples/20_bmp_image.cuff`](../../../examples/20_bmp_image.cuff) writes a picture as a BMP file
and reads its header back.

## Records, arrays and lengths

Records of one format are read one after another by moving the position on by `pack_size`, and `pack_length` says where the data
ends:

```cuff
use DLC:pack
note: a file of readings, each a time in seconds and a temperature
list reading = ["u32le", "f32le"]
str data = pack_encode(reading, [0, 21.5]) + pack_encode(reading, [60, 21.75]) + pack_encode(reading, [120, 22])
number position = 1
loop while position <= pack_length(data) do:
    print(pack_decode(reading, data, position))
    position = position + pack_size(reading)
end
```

```output
[0, 21.5]
[60, 21.75]
[120, 22]
```

An array of numbers, such as the samples of a sound, is a format that names one field as many times as there are numbers, built
with `add` in a loop; one call then writes or reads all of them. A field whose size the data itself gives (a length, then that many
bytes) is read in two steps, the second format made from what the first read:

```cuff
use DLC:pack
note: a length, then that many bytes of text: the second format is made from what the first read
str message = pack_encode(["u16be", "bytes5"], [5, "hello"])
number size = pack_decode("u16be", message)
print(pack_decode(f"bytes{size}", message, 3))
note: a 64-bit count past 2^53 can still be read as two 32-bit halves
list halves = pack_decode(["u32le", "u32le"], [255, 255, 255, 255, 1, 0, 0, 0])
print(halves, halves[2] * 4294967296 + halves[1])
```

```output
hello
[4294967295, 1] 8589934591
```

Positions count bytes, from 1, as positions in a list do. A `str` that holds bytes can be joined with `+`, but its indexes and
slices count characters, so a piece of it is taken with a `bytesN` field at a position rather than with `data[a~b]`.
`pack_decode` reads a `str` where it is, and of a list it looks only at the items the format reads (an item that is not a byte
elsewhere in the list is not its concern), so reading long data a record at a time takes time in proportion to what is read.

## 64-bit fields

A `number` is a double-precision float, which holds every whole number up to 2<sup>53</sup> (9,007,199,254,740,992) exactly and
skips some after that. So a 64-bit field takes a number from -2<sup>53</sup> to 2<sup>53</sup> (from 0 for `u64`), and reading one
whose value is further from zero is `E4-025` rather than a number rounded to a neighbour: such a value is usually an identifier, a
time in nanoseconds or a file offset, where a nearby number is a wrong one. The two halves can be read as `u32` fields, as above,
and combined while the result stays within 2<sup>53</sup>.

## Floats

- **A 32-bit float keeps about seven significant digits.** `pack_encode("f32le", x)` rounds `x` to the nearest float, so reading it
  back gives that float (`0.1` becomes `0.100000001490116`), and 2<sup>24</sup> + 1 becomes 2<sup>24</sup>. A number too small for a float
  becomes 0 or the nearest tiny one; a number too large for one is `E4-025`, where a C program would write infinity.
- **`-0` keeps its sign.** A program can make `-0` (`-0.0`, `0 * -1`), which [prints as `0`](../language.md#2-types-and-values)
  and `is` 0; a float field still writes it with its sign bit set (`8000000000000000` as `f64be`), as C does.
- **Not a number and infinity cannot be read.** A program's numbers are always finite, so a float field whose bytes are NaN or an
  infinity is `E4-025`. Read such bytes with a `bytes4` or `bytes8` field to look at them.

## Errors

| Error | When |
| :--- | :--- |
| `E4-005` | A format that is not a `str` or a list of `str`; a value of the wrong type for its field (a `str` for `u8`, a number for `bytes4`); data that is not a `str` or a list. |
| `E4-010` | The wrong number of arguments. |
| `E4-025` | A field the library does not know (`u24le`, `bytes0`, `"u16le u8"` for two fields); a different number of values than the format takes; a number that is not whole, or outside its field's range, for an integer field, or too large for `f32`; a `bytesN` value that is not N bytes, a `strN` value longer than N bytes or with a zero byte in it; a list of bytes with an item that is not a byte; a position below 1, or data that ends before the format does; a 64-bit value past 2<sup>53</sup> or a float that is NaN or infinite, when reading; a `padN` field given alone to `pack_encode` or `pack_decode`, which has no value to write or give. |
| `E4-026` | A result longer than the [string limit](../limits.md). |

Nothing is cut short or wrapped around: 256 in a `u8` field is an error, not 0, and so is a 3-byte value for `bytes4`. The message
names the field and, in a list, its place (`pack_encode() value 2 (i8) is 128, outside -128 to 127`).

## What this library does not do

- **It knows no C compiler's rules.** A C struct often has padding between its fields that the compiler chose; write it as `padN`
  where it is. There are no bit fields (read the byte and use the bit functions of [`DLC:math`](math.md#bits-and-bases)), no
  24-bit integers (three `u8` or a `bytes3`), and no booleans (a `u8` that is 0 or 1).
- **It has no fields of variable length.** A length-prefixed string, a variable-length integer or a list whose count comes first is
  read in steps, as above.
- **The data is held in memory**, so it is bounded by the [string limit](../limits.md); there is no reading of a stream.
