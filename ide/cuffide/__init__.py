"""What the IDE is made of.

Without a window: `language` (words, colours), `program` (what a text declares), `reports` (cuffc's error reports),
`files`, `text_search`, and `functions`, which tools/docs.py writes.

The window is one class, `app.CuffScriptIDE`, put together from one class for each part: `explorer`, `terminal`, `hints`
and so on. A part makes its own state in `_init_<part>` and its widgets in `_build_...`; what it needs of another part it
calls on `self`.
"""
