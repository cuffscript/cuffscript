# Thanks

CuffScript started as one person's project, and it is better today because other people took the time to try it, read
its code and say what was wrong. A report that finds a fault, or a change that makes the engine faster, is work done for
everyone who runs it. This page names the people who have done that work, and what they did.

## Security reports

- **[Parsa Eynali](https://github.com/ParsaEynali)** (@ParsaEynali) read `engine/dlc/JsonDLC.h` and found that `to_json`
  checked the string limit only after it had written its result, so a string of characters that grow when they are
  escaped could make the engine build text far past the 128 MiB limit before it noticed
  ([#112](https://github.com/cuffscript/cuffscript/issues/112)). The report named the place, explained why it mattered
  and suggested the fix. Following it led to the same problem in `to_str`, f-strings, `csv_write`, `replace` and error
  messages, and all of them were fixed together in v6.9.2.

## Bug reports and code

- **[trokute](https://github.com/trokute)** (@trokute) reported that a fractional index was quietly rounded, so
  `x[1.5]` gave an item instead of an error ([#18](https://github.com/cuffscript/cuffscript/issues/18)), and wrote the
  first change from outside the project to be merged: a loop variable bound in one pass over the scope instead of three,
  and faster build settings ([#34](https://github.com/cuffscript/cuffscript/pull/34)).

## Being added

If you report a problem, fix one or improve the documentation, you are welcome here. Say in your issue or pull request
if you would rather not be named, or how you would like to be. Security problems are reported privately, as the
[Security Policy](SECURITY.md) describes, and are credited here once the fix is released, if you wish.
