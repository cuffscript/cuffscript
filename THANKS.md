# Thanks

CuffScript began as one person's language, and it has grown better because others were willing to spend their own time
on it: running it, reading its code closely and saying plainly when something was wrong. A careful report or a good
change is a gift to everyone who uses the engine after it. This page thanks the people who gave one, and says what each
of them did.

---

## Parsa Eynali ([@ParsaEynali](https://github.com/ParsaEynali))

Read `engine/dlc/JsonDLC.h` closely and found that `to_json` checked the string limit only after it had written its
result, so a string of characters that grow when escaped could make the engine build text far past the limit before it
noticed ([#112](https://github.com/cuffscript/cuffscript/issues/112)). The report named the exact place, explained why
it mattered and proposed the fix. Following it turned up the same fault in `to_str`, f-strings, `csv_write`, `replace`
and error messages, and all of them were fixed in v6.9.2.

Then read `engine/net/HttpClient.h` and saw that `DLC:network` took any `Transfer-Encoding` that merely contained the word
`chunked` for the chunked coding ([#119](https://github.com/cuffscript/cuffscript/issues/119)), and sent the fix with its
tests ([#120](https://github.com/cuffscript/cuffscript/pull/120)). No test had caught it, and reading the rest of the
project the same way turned up the other faults fixed in v6.11.1.

Thank you for looking where few people look, and for reports that made far more than one function safer.

---

## trokute ([@trokute](https://github.com/trokute))

Noticed that a fractional index was quietly rounded, so `x[1.5]` gave an item instead of an error
([#18](https://github.com/cuffscript/cuffscript/issues/18)), the kind of silent mistake that hides bugs in the programs
people write. Then sent a change of their own, binding a loop variable in one pass over the scope instead of three and
tuning the build for speed ([#34](https://github.com/cuffscript/cuffscript/pull/34)).

Thank you for both finding a problem and making the engine faster.
