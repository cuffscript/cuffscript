# `DLC:list`

```cuff
use DLC:list
```

List functions. They return new lists and never change the list you pass in. To change a list in place use an assignment to an element and the `add` and
`remove` statements ([language reference](../language.md#51-places-assignment-add-remove)). The new list is
a shallow copy: lists and maps stored inside it are the same values as in the original, not copies. An argument of the
wrong type is `E4-005` and the wrong number of arguments is `E4-010`.

## Functions

| Function | Result |
| :--- | :--- |
| `list_sort(xs)` | A copy in ascending order. All elements must be numbers, or all must be strings (`E4-005` otherwise); an empty list is fine. Strings are ordered by code point, so every capital letter comes before every lowercase one. |
| `list_sort_by(xs, key)` | A copy of a list of maps or objects, in ascending order of the value that each has under `key`; or, when `key` is a number, of a list of lists, by what each has at that position. See [sorting records](#sorting-records). |
| `list_reverse(xs)` | A copy in reverse order. |
| `list_join(xs, separator)` | The elements of a list of strings joined with `separator`. Every element must already be a string (`E4-005`; use `to_str` first). An empty list gives the empty string. |
| `list_unique(xs)` | A copy with later duplicates removed; the first occurrence stays. Elements are compared by value, so equal lists inside are duplicates too, and `1` and `"1"` are different. |
| `list_sum(xs)`, `list_average(xs)` | The sum and the average of a list of numbers. The sum of an empty list is `0`; the average of an empty list is `E4-025`, and so is a sum too large to represent. |
| `list_flatten(xs)` | A copy with the lists inside it spliced in, one level deep. |
| `list_range(start, end [, step])` | The numbers `start`, `start + step`, `start + 2 * step`, ... up to `end`. `end` is included only when a whole number of steps reaches it. The step defaults to `1`, or to `-1` when `start` is larger than `end`. `start`, `end` and `step` need not be whole numbers; a `step` of `0` is `E4-025`; a step that points away from `end` gives an empty list; a result larger than the [collection limit](../limits.md) is `E4-026`. |

```cuff
use DLC:list
list xs = [5, 3, 9, 3]
print(list_sort(xs), list_unique(xs), list_reverse(xs))
print(list_sum(xs), list_average(xs), length(xs))
print(list_join(["a", "b", "c"], "-"), list_flatten([[1, 2], [3], 4]))
print(list_range(1, 10, 3), list_range(3, 1))
print(index_of(xs, 9), contains(xs, 4))
```

```output
[3, 3, 5, 9] [5, 3, 9] [3, 9, 3, 5]
20 5 4
a-b-c [1, 2, 3, 4]
[1, 4, 7, 10] [3, 2, 1]
3 false
```

## Ranges

`list_range` is the way to build a list of numbers, including fractions and countdowns:

```cuff
use DLC:list
print(list_range(1, 9, 3), list_range(0, 1, 0.25), list_range(5, 1, -2))
print(list_range(1, 5, -1), list_range(2, 2))
```

```output
[1, 4, 7] [0, 0.25, 0.5, 0.75, 1] [5, 3, 1]
[] [2]
```

To repeat something a number of times, `loop repeat number i = 1 ~ 10 do:` needs no list at all.

## Sorting

`list_sort` takes a list whose elements can be put in an order: all numbers, or all strings.

```cuff error E4-005
use DLC:list
print(list_sort([2, "a"]))
```

### Sorting records

`list_sort_by` sorts a list of maps by the value of one key, or a list of objects by one field. The key is written as a `str`, and as a
method the call reads as what it does:

```cuff
use DLC:list
list people = [{"name": "Dana", "age": 31}, {"name": "Mia", "age": 24}, {"name": "Ben", "age": 31}]
loop each map person in people.sort_by("age") do:
    print(person["name"], person["age"])
end
print(people[1]["name"])
```

```output
Mia 24
Dana 31
Ben 31
Dana
```

- **The list you sort is not changed,** as the last line shows. The new list holds the same maps or objects, not copies of them.
- **Items with equal values keep their order:** Dana stays before Ben. So a list is sorted by two things by sorting twice, the less important one first:
  `people.sort_by("name").sort_by("age")`.
- **For the largest first,** reverse the result: `people.sort_by("age").reverse()`. Items with equal values are then reversed too; to keep their order, reverse
  before as well: `people.reverse().sort_by("age").reverse()`.
- **The values must be all numbers or all strings** (`E4-005` otherwise). An item without the key is `E4-009`, an object without the field `E4-033`, and a
  [private](../classes.md) field `E4-034`. The message says which item it is, counting from 1.

**A list of lists** is sorted by a position in them, counted as an index is: from 1, or from the end with a negative number. With
[`map_entries`](map.md), which gives `[key, value]` pairs, that puts a map in the order of its values:

```cuff
use DLC:list, DLC:map
map votes = {"tea": 4, "milk": 1, "juice": 7, "water": 4}
loop each [str drink, number count] in map_entries(votes).reverse().sort_by(2).reverse() do:
    print(drink, count)
end
```

```output
juice 7
tea 4
water 4
milk 1
```

A list without that position is `E4-008`, and position `0` is `E4-007`.

## Copies

```cuff
use DLC:list
list original = [3, 1, 2]
list ordered = list_sort(original)
print(original, ordered)
```

```output
[3, 1, 2] [1, 2, 3]
```
