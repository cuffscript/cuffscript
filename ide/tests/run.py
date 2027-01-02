#!/usr/bin/env python3
"""Drives the IDE's own window class for the faults that only show in a running IDE: a save that fails half way, a
program that prints without end, a window closed while a program runs, a link to a folder that is deleted, and how the
window is divided. It also checks what typing does to the text, the hint with a call's parameters, the Insert menu, the
outline, where a comment ends, the colours after an edit, what is offered for a problem, and the window that comes back
from the taskbar.

    python ide/tests/run.py

Python stands in for cuffc as the program the IDE starts, so nothing has to be built. It needs a display (on a server,
run it under xvfb-run). Exit status 0 when everything passed.
"""

import errno
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import tkinter as tk

import ide
from cuffide import files, fixes, functions, language, program, reports

LIMIT = 90  # seconds for each part; the longest takes some ten
failures = 0


def check(condition, what):
    global failures
    print(("ok    " if condition else "FAIL  ") + what, flush=True)
    failures += not condition


def structure(_folder):
    """The window's class is put together from one class for each part, so a method that two parts define would hide the
    other one without a word."""
    parts = [part for part in ide.CuffScriptIDE.__mro__ if part is not object]
    names = [name for part in parts for name in vars(part) if not name.startswith("__")]
    twice = sorted({name for name in names if names.count(name) > 1})
    check(not twice, f"no two parts of the window define the same name {twice or ''}")

    source = "import sys\nsys.modules['tkinter'] = None\nfrom cuffide import files, fixes, functions, language, program, reports, text_search\n"
    done = subprocess.run([sys.executable, "-c", source], cwd=str(Path(ide.__file__).parent), capture_output=True, text=True)
    check(done.returncode == 0, "what needs no window does not load the window system" + done.stderr[-300:])

    check(reports.extract_error_line("3 | a row of a table") is None and reports.extract_error_line("3 | print(a)", True) == (3, None, None),
          "a line of the program's output is a link to a line only in an error report")


def saving(folder):
    write = files.write_file
    script = folder / "keep.cuff"
    script.write_bytes(b"one\n")
    write(script, "two\nthree\n", "\r\n", True)
    check(script.read_bytes() == b"\xef\xbb\xbftwo\r\nthree\r\n", "a save keeps the line endings and the byte order mark")

    def full_disk(_descriptor):
        raise OSError(errno.ENOSPC, "No space left on device")

    fsync, os.fsync = os.fsync, full_disk
    try:
        write(script, "four", "\n", False)
        check(False, "a save on a full disk is reported")
    except OSError as exc:
        check(exc.errno == errno.ENOSPC, "a save on a full disk is reported")
    finally:
        os.fsync = fsync
    check(script.read_bytes() == b"\xef\xbb\xbftwo\r\nthree\r\n", "and leaves the script as it was")

    def locked(_source, _target):
        raise PermissionError(errno.EACCES, "locked")

    replace, os.replace = os.replace, locked
    try:
        write(script, "five", "\n", False)
    finally:
        os.replace = replace
    check(script.read_bytes() == b"five", "a script that cannot be replaced is written in place")
    check([item.name for item in folder.iterdir()] == ["keep.cuff"], "no temporary file is left")


def deleting(folder):
    outside = folder / "outside"
    outside.mkdir()
    (outside / "kept.cuff").write_bytes(b"kept")
    link = folder / "link"
    if os.name == "nt":
        import _winapi

        _winapi.CreateJunction(str(outside), str(link))
    else:
        link.symlink_to(outside, target_is_directory=True)
    filled = folder / "filled"
    filled.mkdir()
    script = filled / "read_only.cuff"
    script.write_bytes(b"one")
    script.chmod(0o444)
    check(files.is_link(link) and not files.is_link(outside), "a link to a folder is told from a folder")
    files.delete_path(link)
    check(not os.path.lexists(link), "deleting a link to a folder removes the link")
    check((outside / "kept.cuff").read_bytes() == b"kept", "and leaves the folder it leads to")
    files.delete_path(filled)
    check(not filled.exists(), "deleting a folder removes a read-only file in it")

    def refused(path, *_args, **_kwargs):
        raise PermissionError(errno.EACCES, "Permission denied", str(path))

    scandir, os.scandir = os.scandir, refused
    try:
        files.delete_path(outside)
        check(False, "a folder that cannot be read is reported")
    except OSError as exc:
        check(exc.errno == errno.EACCES, "a folder that cannot be read is reported")
    finally:
        os.scandir = scandir


def highlighting(_folder):
    def comments(source):
        return [source[a:b] for a, b, tag in language.scan_highlights(source) if tag == "comment"]

    check(comments("  note:\na\nendnote print(1)\nprint(2)\n") == ["note:\na\nendnote print(1)"],
          "the line that ends a comment on lines of its own is all comment")
    check(comments("x = 1 note:\na\nendnote + 5\nprint(2)\n") == ["note:\na\nendnote"],
          "after a comment that began behind code the statement goes on")
    check(comments("note:\nendnotes legendnote my_endnote\nendnote\nprint(2)\n") == ["note:\nendnotes legendnote my_endnote\nendnote"],
          "only the word itself ends a comment")


    source = "x = m.end\ny = m.keys().count()\nuse a from ./lib/end or_else do: end\n"
    words = [(source[a:b], tag) for a, b, tag in language.scan_highlights(source)]
    check(("keys", "builtin") in words and ("./lib/end", "string") in words and words.count(("end", "keyword")) == 1,
          "a word after a dot is a member and the path of a use is one piece, whatever words are in them")
    source = ("loop repeat number i = by ~ by * 2 by by do: f(by) end\nf() or_else as Error e do: end\nnumber by = 2\n"
              "loop repeat number by = 1 ~ 3 do: end\nlist as = [1~2]\nprint(as, by)\n")
    words = [(source[a:b], a, tag) for a, b, tag in language.scan_highlights(source)]
    check([(word, start) for word, start, tag in words if tag == "keyword" and word in ("by", "as")]
          == [("by", source.index(" by by") + 1), ("as", source.index(" as ") + 1)],
          "`by` behind the range of a loop and `as` behind `or_else` are words of the language, and names elsewhere")


class Editor:
    """The IDE with one tab whose text a test sets and reads. Keys are handed to what the IDE binds to them and not sent
    through the window system, which gives them to whatever window has the keyboard, and the clipboard is one of its own:
    the system's belongs to the user, and to every other program."""

    def __init__(self, folder):
        self.root = tk.Tk()
        self.errors = []
        self.root.report_callback_exception = lambda _type, error, _trace: self.errors.append(error)
        clipboard = []
        self.root.clipboard_clear = clipboard.clear
        self.root.clipboard_append = clipboard.append

        def clipboard_get():
            if not clipboard:
                raise tk.TclError("nothing in the clipboard")
            return "".join(clipboard)

        self.root.clipboard_get = clipboard_get
        self.app = ide.CuffScriptIDE(self.root)
        self.app.new_file()
        self.app.editor.unbind("<FocusOut>")
        self.folder = folder
        self.turn(0.3)

    def turn(self, seconds=0.02):
        end = time.monotonic() + seconds
        while True:
            self.root.update()
            if time.monotonic() >= end:
                return
            time.sleep(0.002)

    def colour(self):
        """Waits for the colours. The first letter of a new kind can take its time: its font has to be found."""
        end = time.monotonic() + 5
        self.turn()
        while self.app.highlight_job is not None and time.monotonic() < end:
            self.turn()

    def set(self, text):
        """The text, with the cursor at `|`."""
        editor = self.app.editor
        self.app.close_hint()
        at = text.index("|")
        text = text[:at] + text[at + 1 :]
        editor.delete("1.0", "end")
        editor.insert("1.0", text)
        editor.edit_reset()
        editor.mark_set("insert", f"1.0+{at}c")
        editor.see("insert")  # the window is as high as the screen lets it be
        self.colour()  # which tells a comment that began above

    def get(self):
        editor = self.app.editor
        before = editor.get("1.0", "insert")
        return before + "|" + editor.get("insert", "end-1c")

    def type(self, text):
        app, event = self.app, tk.Event()
        event.state = 0
        for event.char in text:
            if event.char == "\n":
                app.insert_newline(event)
            elif app.auto_pair(event) != "break":
                app.editor.insert("insert", event.char)
            app.on_key_release(event)
            self.turn(0)

    def hint(self):
        """The hint's text with the current parameter in < >, or None."""
        self.turn(0.02)
        if self.app.hint is None:
            return None
        text = self.app.hint.winfo_children()[0]
        shown = text.get("1.0", "end-1c")
        ranges = text.tag_ranges("current")
        for index in reversed(range(0, len(ranges), 2)):
            first, last = (text.count("1.0", at, "chars") for at in ranges[index : index + 2])
            first, last = (value[0] if isinstance(value, tuple) else value or 0 for value in (first, last))
            shown = f"{shown[:first]}<{shown[first:last]}>{shown[last:]}"
        return shown

    def close(self):
        for doc in self.app.docs:
            doc.dirty = False
        self.app.close_window()


def editing(folder):
    window = Editor(folder)
    app, editor = window.app, window.app.editor
    root = window.root

    root.clipboard_clear()
    root.clipboard_append("kept")
    window.set("abc|")
    app.copy()
    app.cut()
    check(root.clipboard_get() == "kept", "copying with nothing selected leaves the clipboard as it is")
    window.set("one two|")
    editor.tag_add("sel", "1.0", "1.3")
    app.paste()
    pasted = editor.get("1.0", "end-1c")
    app.undo()
    check(pasted != "one two" and editor.get("1.0", "end-1c") == "one two", "one Undo takes back a paste over a selection")

    window.set("    a = 1\n    b = 2\nc = 3|")
    editor.tag_add("sel", "1.9", "3.5")
    window.type("\n")
    check(editor.get("1.0", "end-1c") == "    a = 1\n    ", "Enter over a selection is indented as the line it starts in")
    window.set("if a do:\n      |")
    app.smart_backspace()
    check(editor.get("2.0", "end-1c") == "    ", "Backspace goes back to the level of indentation before")
    window.set("use greetings from ./lib or_else do:\n    print(1)\nend\n|print(2)\n")
    app._add_library("math")
    check(editor.get("1.0", "2.0") == "use DLC:math\n", "a `use` is not put into the handler of another one")
    window.set("use DLC:list\n|print(2)\n")
    app._add_library("math")
    check(editor.get("2.0", "3.0") == "use DLC:math\n", "but below the others")

    for text, wanted in (("a\r\nb\r\nc\n", "\r\n"), ("a\r\nb\nc\nd\n", "\n"), ("a\r\nb", "\r\n"), ("a", "\n")):
        path = folder / "ends.cuff"
        path.write_bytes(text.encode())
        app.load_file(path)
        check(app.line_ending == wanted, f"a file is saved with the line ends that most of its lines have {text!r}")
        shown = (app.editor.index("insert"), app.position_var.get())
        check(shown == ("1.0", "Ln 1, Col 1"), f"a file is opened with the cursor at its beginning {shown}")
        app.close_current_document()

    window.set("\n".join(f"line {n}" for n in range(200)) + "|")
    editor.see("insert")
    window.type("\n")
    check(editor.bbox("insert"), "Enter on the last line in sight keeps the cursor in sight")
    root.clipboard_clear()
    root.clipboard_append("p\n" * 100)
    app.paste()
    window.turn()
    check(editor.bbox("insert"), "and so does a paste")

    window.set("|")
    window.type("one\ntwo\nthree\n")
    app.undo()
    check(editor.get("1.0", "end-1c") == "one\ntwo\n", "Undo takes back one line and not all that was typed")

    for before, after, what in (
        ("if a do:|", "if a do:\n    |", "after do:"),
        ("if a do: note: why|", "if a do: note: why\n    |", "after do: with a comment behind it"),
        ("note: what to do:|", "note: what to do:\n|", "after a comment that ends in do:"),
        ("note:\n  what to do:|\nendnote", "note:\n  what to do:\n  |\nendnote", "inside a comment of several lines"),
        ('print("do:|")', 'print("do:\n|")', "inside a text"),
        ("    print(1,|", "    print(1,\n        |", "after a bracket opened on the line"),
        ("    print(1,\n      2,|", "    print(1,\n      2,\n      |", "on a line inside that bracket"),
        ("    print(1,\n      2)|", "    print(1,\n      2)\n    |", "after the bracket is closed"),
        ("func f(\n    number a\n) do:|", "func f(\n    number a\n) do:\n    |", "after a header of several lines"),
        ("print(1)|", "print(1)\n|", "after a line that is complete"),
        ("list xs = [|]", "list xs = [\n    |\n]", "between two brackets"),
    ):
        window.set(before)
        window.type("\n")
        check(window.get() == after, f"the indentation {what}" + ("" if window.get() == after else f": {window.get()!r}"))

    popup, tk.Menu.tk_popup = tk.Menu.tk_popup, lambda *_args: None
    window.set('func printed() do: end\nstr s = "\U0001F600\U0001F600" + pri|')
    app.autocomplete()
    words = [app.completion_menu.entrycget(n, "label") for n in range(app.completion_menu.index("end") + 1)]
    app.completion_menu.invoke(words.index("printed"))
    check("print" in words and window.get().endswith('"\U0001F600\U0001F600" + printed|'),
          "completion knows the functions of the file, and an emoji on the line does not move it")
    tk.Menu.tk_popup = popup

    class Keys(dict):
        bind = dict.__setitem__

    def press(sequence, state):
        event = tk.Event()
        event.state = state
        return keys[sequence](event) if sequence in keys else None

    keys, done = Keys(), []
    app._bind_shortcut(keys, "<Control-s>", lambda: done.append("save"))
    app._bind_shortcut(keys, "<Control-Shift-S>", lambda: done.append("save as"))
    pressed = [press("<Control-s>", 4), press("<Control-S>", 6), press("<Control-Shift-S>", 5), press("<Control-Shift-s>", 7)]
    check(done == ["save", "save", "save as", "save as"] and pressed == ["break"] * 4 and press("<Control-S>", 5) is None,
          "a shortcut is the same with Caps Lock on, and another one with Shift")

    source = ("func number area(\n    number w, note: wide\n    number h = (1 + 2)\n) do:\n"
              "    use a from ./end/end\nend\nnumber z = 1\n")
    saved = [folder / "one.cuff", folder / "two.cuff"]
    for path in saved:
        path.write_text("print(1)\n", encoding="utf-8")
        app.load_file(path)
    app.new_file()
    named = [app._display_name(doc) for doc in app.docs]
    app.close_current_document()
    lost = app._find_document(files.resolve_path(saved[1]))
    app._detach_document(lost)
    check(named == ["Untitled", "Untitled 2", "one.cuff", "two.cuff", "Untitled 3"] and app._display_name(lost) == "Untitled 3",
          "a new file, and one deleted under its tab, are numbered among those without a file")

    symbols = program.outline_symbols(source, language.scan_highlights(source))
    check([(item["name"], item["detail"], item["line"], item["end_line"]) for item in symbols]
          == [("area", "(number w, number h = (1 + 2))", 1, 6), ("z", "number", 7, 7)],
          "the outline shows parameters written over several lines, and a path does not end a function")
    names = "[number low, str high] = f()\nconstant [list XS] = g()\n[a, b]\nloop each [str k, any v] in m do:\n    [number i] = v\nend\n"
    symbols = program.outline_symbols(names, language.scan_highlights(names))
    check([(item["kind"], item["name"], item["detail"], item["line"], item["col"]) for item in symbols]
          == [("variable", "low", "number", 1, 8), ("variable", "high", "str", 1, 17), ("constant", "XS", "list", 2, 15)],
          "the outline shows every variable of a declaration with names in brackets")
    check(not window.errors, f"nothing failed on the way {window.errors or ''}")
    window.close()


def hints(folder):
    (folder / "my lib").mkdir()
    (folder / "my lib" / "tools.cuff").write_text("note: from the module\nfunc str helper(str text) do: return text end\n", encoding="utf-8")
    window = Editor(folder)
    app, editor = window.app, window.app.editor
    app.doc.path = folder / "main.cuff"

    window.set("|")
    window.type("split")
    check(window.hint() is None, "no hint while a name is typed")
    window.type("(")
    check(window.get() == "split(|)" and window.hint() == "split(<text>, pattern)\nThe pieces of the text between the fits, as a list.",
          "an opening bracket shows the parameters of a function")
    window.type("a,")
    check("split(text, <pattern>)" in window.hint(), "a comma goes on to the next one")
    window.type('"b, c')
    check("split(text, <pattern>)" in window.hint(), "a comma in a text does not")
    editor.mark_set("insert", "end-1c")
    app.on_key_release()
    check(window.hint() is None, "leaving the call closes it")
    editor.mark_set("insert", "1.7")
    app.on_key_release()
    check(window.hint() is None, "and moving into one does not open it")
    app.show_parameters()
    check("split(<text>, pattern)" in window.hint(), "Show Parameters does")
    app.escape()
    check(window.hint() is None, "Escape closes it")

    program = (
        'use DLC:list\nuse tools from "./my lib"\nnote: how big it is\nfunc area(\n    number w,\n    list h = [1, 2]\n) do:\n    return 1\nend\n'
        "class Shape do:\n    func init(str name) do: end\n    func Shape grow(number by) do: return self end\nend\n"
        "class Box extends Shape do:\n    func upper(any x) do: end\n    func test() do:\n        self.grow(1)\n    end\nend\n"
        "Box b = Box(1)\nstr s = \"\"\n"
    )
    for call, expected, what in (
        ("area(1, |)", "area(number w, <list h = [1, 2]>)\nhow big it is", "a function of the file, with the comment above it"),
        ("Box(|)", "Box(<str name>)", "a class: the init it has or inherits"),
        ("helper(|)", "helper(<str text>)\nfrom the module", "a function of a module"),
        ("b.grow(|)", "Shape.grow(<number by>)", "a method, found through the type of the variable"),
        ("b.upper(|)", "Box.upper(<any x>)", "a method with the name of a built-in one"),
        ("s.upper(|)", "upper()\nThe string in upper or lower case.", "a built-in method, without the value it is called on"),
        ("list_range(1, 5, |)", "list_range(start, end [, <step>])\nThe numbers start, start + step, start + 2 * step, ... up to end.", "a parameter that may be left out"),
        ("math_max(1, 2, 3, |)", "math_max(a, <...>)\nThe smallest or largest of one or more numbers, or of the numbers in a single list.\nNeeds: use DLC:math",
         "any number of values, and a library that is not loaded"),
        ("print(area(1), [2, (3 + |)])", "print(a, <b>, ...)\nWrites its arguments to standard output separated by single spaces, then a line feed.",
         "the call around a list and a group"),
        ("print(1,\n    2, |\n)", "print(a, b, <...>)\nWrites its arguments to standard output separated by single spaces, then a line feed.", "a call over several lines"),
        ("area(1, 2, |)", "area(number w, list h = [1, 2])\nhow big it is", "too many arguments: none is marked"),
        ("nothing(|)", None, "a function nobody knows"),
        ("if (|)", None, "a group after a keyword"),
        ("func fresh(|)", None, "a function being declared"),
        ("func number fresh(|)", None, "a function being declared with the type it returns"),
        ("print(1) note: area(|", None, "a comment"),
        ("print(\nif area(1) is 1 do: |", None, "a line after one that was not finished"),
    ):
        window.set(program + call)
        app.update_hint(True)
        shown = window.hint()
        check(shown == expected, f"the hint for {what}" + ("" if shown == expected else f": {shown!r}"))
    window.set("class A do:\n    func go(number n) do: end\n    func run() do:\n        self.go(|)\n    end\nend\n")
    app.update_hint(True)
    check(window.hint() == "A.go(<number n>)", "the hint for a method of self")
    window.set("class A do:\n    func go(number n) do: end\nend\nfunc f(list rows) do:\n    loop each [number k, A one] in rows do: one.go(|) end\nend\n")
    app.update_hint(True)
    check(window.hint() == "A.go(<number n>)", "the hint for a method of a variable that is declared in brackets")

    window.set("print(1)\n" * 60 + "print(|)")
    editor.see("insert")
    app.update_hint(True)
    window.turn()
    top, bottom = app.hint.winfo_y(), app.hint.winfo_y() + app.hint.winfo_height()
    line = editor.bbox("insert")
    check(top >= 0 and bottom <= editor.winfo_height() and (bottom <= line[1] or top >= line[1] + line[3]),
          "at the bottom of the editor the hint is above the line, and never over it")
    editor.yview_moveto(0)
    check(window.hint() is None, "scrolling the call out of sight closes it")
    app.show_parameters()
    check(window.hint() and editor.bbox("insert"), "Show Parameters brings the call back in sight")

    # ---- the Insert menu
    popup, tk.Menu.tk_popup = tk.Menu.tk_popup, lambda *_args: None
    grab, tk.Menu.grab_release = tk.Menu.grab_release, lambda *_args: None

    def entries(menu):
        end = menu.index("end")
        return [] if end is None else [menu.entrycget(n, "label") if menu.type(n) != "separator" else "" for n in range(end + 1)]

    def pick(*labels):
        event = tk.Event()
        event.widget = editor
        event.x, event.y = (editor.bbox("insert") or (0, 0))[:2]
        event.x_root = event.y_root = 0
        app.show_editor_menu(event)
        menu = app.insert_menu
        for label in labels[:-1]:
            menu = editor.nametowidget(menu.entrycget(entries(menu).index(label), "menu"))
        menu.invoke(entries(menu).index(labels[-1]))
        window.turn()

    window.set("note: a program\nuse DLC:math\nprint(1)\n|")
    pick("DLC:list", "list_range(start, end [, step])")
    check(window.get() == "note: a program\nuse DLC:math\nuse DLC:list\nprint(1)\nlist_range(|)" and "<start>" in (window.hint() or ""),
          "the menu inserts a call, the use of its library, and shows the parameters" + repr(window.get()))
    app.undo()
    check(editor.get("1.0", "end-1c") == "note: a program\nuse DLC:math\nprint(1)\n", "which one Undo takes back")
    window.set("note: only a comment\n|")
    pick("DLC:time", "time_now()")
    check(window.get() == "note: only a comment\nuse DLC:time\ntime_now()|", "a use goes below the comment a file begins with")
    window.set("|x")
    editor.tag_add("sel", "1.0", "1.1")
    pick("Built-in Function", "to_str(x)")
    check(window.get() == "to_str(x|)", "a call goes around the selection")
    window.set("func area(number w) do: end\n|")
    pick("From This File", "area(number w)")
    check(window.get().endswith("\narea(|)"), "the functions of the file are in the menu")
    window.set("|")
    pick("Keyword", "or_else")
    check(window.get() == "or_else|", "and so are the keywords")
    listed = {label.split("(")[0] for n in range(app.insert_menu.index("end") + 1)
              if app.insert_menu.type(n) == "cascade" and app.insert_menu.entrycget(n, "label")[:4] in ("DLC:", "Buil")
              for label in entries(editor.nametowidget(app.insert_menu.entrycget(n, "menu")))}
    check(listed == set(functions.FUNCTIONS), "every function is in the menu")
    tk.Menu.tk_popup, tk.Menu.grab_release = popup, grab
    check(not window.errors, f"nothing failed on the way {window.errors or ''}")
    window.close()


def problems(folder):
    window = Editor(folder)
    app, editor = window.app, window.app.editor
    app.schedule_problems = lambda: None  # the problems are put in here, as cuffc reports them

    def colours():
        """What the editor shows, as the scan of its text would have it."""
        source = editor.get("1.0", "end-1c")
        wanted = language.tag_indexes(source, language.scan_highlights(source))
        return all([str(index) for index in editor.tag_ranges(tag)] == wanted.get(tag, [])
                   for tag in ("keyword", "builtin", "type", "string", "pattern", "comment", "number", "function", "operator"))

    window.set('number a = 1\nprint("text", a) note: why\nstr s = f"{a}"\n|')
    right = colours()
    for index, text in (("2.0", "note:\n"), ("2.0", 'print("open\n'), ("1.0", "x"), ("1.0", "\U0001F600 = 1\n"), ("2.3", "\n" * 3)):
        editor.insert(index, text)
        window.colour()
        right = right and colours()
        app.undo()
        window.colour()
        right = right and colours()
    check(right, "after an edit and after Undo every colour is where the scan of the text has it")

    numbers = app.line_numbers
    window.set("a\n" * 30 + "|")
    editor.delete("5.0", "20.0")
    window.turn()
    fewer = numbers.get("1.0", "end-1c")
    editor.insert("1.0", "b\n" * 5)
    window.turn()
    check(fewer == "\n".join(map(str, range(1, 17))) and numbers.get("1.0", "end-1c") == "\n".join(map(str, range(1, 22))),
          "the line numbers follow lines that are deleted and added")

    window.set("line\n" * 300 + "|")
    editor.yview("100.0")
    window.turn(0.1)
    if sys.platform == "win32":
        def top_of(widget):
            line = widget.index("@0,0")
            return int(line.split(".")[0]) - widget.dlineinfo(line)[1] / widget.dlineinfo(line)[3]

        event = tk.Event()
        event.state, event.delta = 0, -120
        before = top_of(editor)
        for _ in range(4):
            app.on_mouse_wheel(event, app.doc)
        window.turn(0.1)
        moved = top_of(editor) - before
        check(5.5 < moved < 6.5 and abs(top_of(editor) - top_of(numbers)) < 0.1,
              f"four steps of the wheel are six lines, for the line numbers too ({moved:.2f})")

    def report(line, column, length, code, message, hint=""):
        return {"line": line, "column": column, "length": length, "code": code, "message": message, "hint": hint}

    def put(source, *found):
        window.set(source)
        app._finish_problems(app.doc, None, list(found))
        window.turn()

    put('number total = 1\n|print(totl)\nprint(str_upper("a"))\n', report(2, 7, 4, "E4-001", "undefined variable 'totl'"),
        report(3, 7, 9, "E4-002", "undefined function 'str_upper'", "it comes from a library: add 'use DLC:string'"))
    check([str(index) for index in numbers.tag_ranges("problem")] == ["2.0", "2.1", "3.0", "3.1"], "the numbers of the lines with a problem are marked")
    put("note:\n|", report(2, 1, 1, "E2-001", "unterminated multi-line comment"))
    marked = numbers.tag_ranges("problem")
    put("print(1)\n|")
    check(marked and not numbers.tag_ranges("problem"), "the mark of an empty line's number goes with its problem")
    put('number total = 1\n|print(totl)\nprint(str_upper("a"))\n', report(2, 7, 4, "E4-001", "undefined variable 'totl'"),
        report(3, 7, 9, "E4-002", "undefined function 'str_upper'", "it comes from a library: add 'use DLC:string'"))
    editor.insert("1.0", "note: one more line\n")
    window.turn()
    app.next_problem()
    where = [editor.index("insert")]
    shown = [app.problem_tip_of[0]["code"] if app.problem_tip_of else None]
    app.next_problem()
    where.append(editor.index("insert"))
    app.next_problem()
    where.append(editor.index("insert"))
    app.next_problem(-1)
    where.append(editor.index("insert"))
    shown.append(app.problem_tip_of[0]["code"] if app.problem_tip_of else None)
    check(where == ["3.6", "4.6", "3.6", "4.6"] and shown == ["E4-001", "E4-002"],
          f"F8 goes from one problem to the next and around, also after an edit above them, and shows it {where} {shown}")
    app.escape()
    check(app.problem_tip is None and app.find_visible is False, "Escape closes its box")

    box = editor.bbox("3.7")
    event = tk.Event()
    event.widget, event.x, event.y = editor, box[0] + 2, box[1] + 3
    app.on_editor_motion(event)
    window.turn(0.6)
    texts = [label.cget("text") for label in app.problem_tip.winfo_children()[0].winfo_children()] if app.problem_tip else []
    check(texts[:1] == ["undefined variable 'totl'"] and "Quick Fix" in texts[-1], f"the pointer on an underline opens the box {texts}")
    event.x, event.y = editor.bbox("1.0")[:2]
    app.on_editor_motion(event)
    check(app.problem_tip is None, "and off it closes it")

    popup, tk.Menu.tk_popup = tk.Menu.tk_popup, lambda *_args: None
    grab, tk.Menu.grab_release = tk.Menu.grab_release, lambda *_args: None
    before = editor.get("1.0", "end-1c")
    editor.mark_set("insert", "3.8")
    app.quick_fix()
    app.fix_menu.invoke(0)
    fixed = editor.get("3.0", "3.end")
    editor.mark_set("insert", "4.0")
    app.quick_fix()
    app.fix_menu.invoke(0)
    check(fixed == "print(total)" and editor.get("1.0", "2.end") == "note: one more line\nuse DLC:string",
          "Quick Fix corrects a name, and adds the use of a library")
    app.undo()
    app.undo()
    check(editor.get("1.0", "end-1c") == before, "each of which one Undo takes back")
    put("number total = 1\nprint(to|tl)\n", report(2, 7, 4, "E4-001", "undefined variable 'totl'"))
    editor.insert("insert", "x")
    app.quick_fix()
    check(app.status_var.get() == "No quick fix for this problem", "nothing is offered for a name that has changed since")
    loop = "list xs = []\n|loop repeat number i = 1 ~ length(xs) do:\n    print(xs[i])\nend\n"
    put(loop, *fixes.advice_for(loop.replace("|", "")))
    marks = [[str(index) for index in where.tag_ranges(tag)] for where, tag in ((editor, "advice"), (numbers, "advice"), (editor, "problem"))]
    red = app.problems_tab.cget("foreground") == "#f48771"
    app.quick_fix()
    app.fix_menu.invoke(0)
    check(marks == [["2.27", "2.37"], ["2.0", "2.1"], []] and not red and editor.get("2.0", "2.end") == "loop repeat number i = 1 ~ length(xs) by 1 do:",
          f"an advice is no mistake: it has a colour of its own, and Quick Fix follows it {marks}")
    tk.Menu.tk_popup, tk.Menu.grab_release = popup, grab
    put("number total = 1\nprint(to|tl)\n", report(2, 7, 4, "E4-001", "undefined variable 'totl'"))
    app.doc.checked_key = (editor.get("1.0", "end-1c"), app._engine_key())
    editor.delete("2.0", "2.end")
    app.undo()
    lost = app.problem_places()
    app.check_problems()
    check(not lost and [place[:2] for place in app.problem_places()] == [("2.6", "2.10")], "a problem whose text comes back is marked again")

    rows = app.problem_list
    message = "a long message that goes on and on " * 12 + "to its end"
    put("print(a)\nprint(b)\nprint(c)\n|", report(1, 7, 1, "E4-001", "the first"), report(2, 7, 1, "E4-002", message, "what to do"),
        report(3, 7, 1, "E4-003", "the third"))
    app.show_problems()
    window.turn(0.1)

    def click(index, button=1):
        event = tk.Event()
        rows.see(index)
        box = rows.bbox(index)
        event.x, event.y, event.x_root, event.y_root = box[0] + 1, box[1] + 3, 0, 0
        (app.on_problem_click if button == 1 else app.show_problem_menu)(event)

    lines = rows.count("2.0", "2.end", "displaylines")
    lines = lines[0] if isinstance(lines, tuple) else lines
    check(lines and lines > 1 and rows.cget("wrap") == "word", f"a long message goes on in the next line ({lines})")
    click("2.60")
    there = editor.index("insert")
    app.copy_problem()
    copied = app.root.clipboard_get()
    name = app._display_name(app.doc)
    check(there == "2.6" and copied == f"{message}   {name} [Ln 2, Col 7]  E4-002\nhint: what to do",
          f"a click on a problem goes to it, and it can be copied {there}")
    app.choose_problem(1)
    app.choose_problem(1)
    app.on_problem_return()
    there = editor.index("insert")
    rows.tag_add("sel", "1.1", "1.10")
    click("1.5")
    app.copy_problem()
    check(there == "3.6" and editor.index("insert") == "3.6" and app.root.clipboard_get() == "the first",
          "the keys choose one too, and a selection of text stays where it is and is what is copied")
    rows.tag_remove("sel", "1.0", "end")
    popup, tk.Menu.tk_popup = tk.Menu.tk_popup, lambda *_args: None
    grab, tk.Menu.grab_release = tk.Menu.grab_release, lambda *_args: None
    click("4.3", 3)
    app.problem_menu.invoke("Copy")
    one = app.root.clipboard_get()
    app.problem_menu.invoke("Copy All")
    check(one.startswith("the third") and app.root.clipboard_get().count("\n") == 3 and editor.index("insert") == "3.6",
          "the right-click menu copies one or all, and leaves the cursor in the text alone")
    tk.Menu.tk_popup, tk.Menu.grab_release = popup, grab
    below = tk.Event()
    below.x, below.y = 5, rows.winfo_height() * 3
    before = app.problem_current
    app.on_problem_click(below)
    check(app.problem_current == before, "a click below the last one is a click on nothing")

    app.apply_theme("dark")
    app.apply_theme("light")
    check(app.output.cget("insertbackground") == "#cccccc" and rows.cget("background") == "#1e1e1e",
          "after a change of the theme the terminal has a cursor that can be seen")
    check(not window.errors, f"nothing failed on the way {window.errors or ''}")
    window.close()

    visible = "add 'global n' before using it"
    for source, line, word, code, hint, wanted, what in (
        ("number n = 1\nfunc f(\n    number a\n) do:\n    print(n)\nend\n", 5, "n", "E4-001", visible, [(5, "    global n")],
         "a global is bridged below a header of several lines"),
        ("number n = 1\nfunc f() do: print(n) end\n", 2, "n", "E4-001", visible, [], "but not in a function on one line"),
        ("number count = 1\nfunc f(number cost) do:\n    print(cont)\nend\n", 3, "cont", "E4-001", "", [None],
         "a name is looked for where the function can see it"),
        ("print(max(1, 2))\n", 1, "max", "E4-002", "did you mean `math_max` of DLC:math?", [None], "a function of a library"),
        ("print(zzz)\n", 1, "zzz", "E4-001", "", [], "nothing that is like it"),
        ("use price from ./lib\nprint(rate)\n", 2, "rate", "E4-001", "it belongs to the module 'price': read it as `price.rate`", [None],
         "a variable of a module"),
    ):
        found = fixes.fixes_for({"code": code, "hint": hint}, word, source, line)
        check([item["insert"] for item in found] == wanted, f"quick fixes: {what} {[item['label'] for item in found]}")

    counting = "loop repeat number i = 1 ~ length(xs) do: end\n"
    for source, wanted, what in (
        (counting, 1, "a loop over the positions of what may be empty"),
        (counting.replace(" do:", " by 1 do:"), 0, "one that says which way to count"),
        ("if length(xs) > 0 do:\n    " + counting + "end\n", 0, "one behind a test of the length"),
        ("list xs = [1]\n" + counting, 0, "a list that has something in it"),
        ("list xs = []\n" + counting, 1, "a list that begins empty"),
        ("note: " + counting + 'print("' + counting.strip() + '")\n', 0, "a comment and a text"),
        (counting.replace("1 ~", "2 ~"), 0, "a range that does not begin at 1"),
        ("list xs = []\nxs += [1]\n" + counting, 0, "a list that something is added to"),
    ):
        check(len(fixes.advice_for(source)) == wanted, f"advice: {what}")


def layout(_folder):
    root = tk.Tk()
    app = ide.CuffScriptIDE(root)
    check(getattr(app, "app_icon", None), "run from the repository, the window has the program's icon")

    def heights(wanted=0):
        # On a busy computer the window manager can take its time with the new height.
        for turn in range(500):
            root.update()
            if turn >= 40 and wanted in (0, root.winfo_height()):
                break
            time.sleep(0.01)
        return [root.nametowidget(str(pane)).winfo_height() for pane in app.paned.panes()]

    editor, terminal = heights()
    check(editor > terminal >= 200, f"the editor starts with more room than the terminal ({editor} and {terminal})")
    root.geometry("1080x680")
    shorter, same = heights(680)
    check(shorter < editor and same == terminal, f"a change of the window's height goes to the editor ({shorter} and {same})")
    app.close_window()


def coming_back(folder):
    """The window is minimised and brought back. The messages of Windows are posted, as the taskbar does it."""
    window = Editor(folder)
    app, root = window.app, window.root
    (folder / "one.cuff").write_bytes(b"")
    app.set_folder(folder)
    first = app.tree.get_children(app.tree.get_children()[0])
    event = tk.Event()
    event.widget = root

    def catch_up():
        app.tree_refreshed = 0
        app.on_root_focus_in(event)
        window.turn(0.3)
        return app.tree.get_children(app.tree.get_children()[0])

    same = catch_up()
    (folder / "two.cuff").write_bytes(b"")
    more = catch_up()
    check(same == first and len(more) == 2, "the explorer is filled again only when the folder has changed")
    if sys.platform != "win32":
        return window.close()

    import ctypes
    from ctypes import wintypes

    from cuffide.window import ThreadInfo

    user32 = ctypes.WinDLL("user32")
    user32.ShowWindowAsync.argtypes = [wintypes.HWND, ctypes.c_int]
    frame = int(root.wm_frame(), 16)

    def in_front():
        """As the IDE asks, but of its own thread, so that it does not matter what else is on the screen."""
        info = ThreadInfo(size=ctypes.sizeof(ThreadInfo))
        user32.GetGUIThreadInfo(ctypes.windll.kernel32.GetCurrentThreadId(), ctypes.byref(info))
        return info.active == frame

    def has_keyboard():
        return bool(str(root.tk.call("focus", "-displayof", ".")))

    minimise, restore, show_only = 6, 9, 4
    looks = []
    for command in (restore, show_only):
        user32.ShowWindowAsync(frame, minimise)
        window.turn(0.3)
        looks.append((root.state(), root.attributes("-alpha")))
        user32.ShowWindowAsync(frame, command)
        window.turn(0.6)
        looks.append((root.state(), root.attributes("-alpha")))
    check(looks == [("iconic", 0.0), ("normal", 1.0)] * 2, f"a minimised window comes back when it is drawn {looks}")
    app._window_in_front = in_front
    if in_front():
        window.turn(0.1)
        user32.SetFocus(None)
        window.turn(0.05)
        lost = not has_keyboard()
        app.output.event_generate("<Button-1>", x=50, y=15)
        window.turn(0.05)
        check(lost and str(root.focus_get()) == str(app.output), "a click gives the cursor also when the keyboard was nowhere")
        user32.SetFocus(None)
        window.turn(1.2)
        check(has_keyboard(), "and without one it comes back by itself")
    check(not window.errors, f"nothing failed on the way {window.errors or ''}")
    window.close()


def running(folder):
    root = tk.Tk()
    root.withdraw()
    app = ide.CuffScriptIDE(root)
    app.confirm_close = lambda _doc: True
    app.engine_path = Path(sys.executable)
    app.set_folder(folder)

    def turn(seconds, until=lambda: False):
        """Runs the window for a time; gives the longest it went without answering."""
        worst, last = 0, time.monotonic()
        end = last + seconds
        while time.monotonic() < end and not until():
            root.update()
            now = time.monotonic()
            worst, last = max(worst, now - last), now
            time.sleep(0.001)
        return worst

    def run(source):
        app.editor.delete("1.0", "end")
        app.editor.insert("1.0", source)
        app.start_run()

    turn(0.5)
    run("import sys\nfor i in range(100000):\n    print('line', i)\nprint('last', file=sys.stderr)\n")
    turn(20, until=lambda: not app.running)
    shown = app.output.get("1.0", "end-1c")
    check(not app.running and "line 99999\n" in shown and "last\n" in shown, "all that a program prints before it ends is shown")

    run("while True:\n    print('x' * 60)\n")
    worst = turn(3)
    check(app.running and worst < 1, f"a program that prints without end leaves the window answering (longest wait {worst:.2f} s)")
    app.stop_code()
    turn(5, until=lambda: not app.running)
    check(not app.running, "and Stop ends it")

    run("while True:\n    print('x' * 60)\n")
    turn(1)
    app.close_window()
    left = [item.name for item in folder.iterdir() if item.name.startswith(".cuffscript_ide_")]
    check(not left, "closing the window while a program runs leaves no temporary file")


def main():
    # The fault this looks for is a window that never answers again, so nothing in the main thread could report it.
    def give_up(part):
        print(f"FAIL  the IDE stopped answering in the part '{part}'", flush=True)
        os._exit(1)

    # Tkinter only prints an error in what a key, a click or a timer calls.
    tk.Tk.report_callback_exception = lambda _root, _type, error, _trace: check(False, f"nothing fails in the window: {error!r}")

    for test in (structure, saving, deleting, highlighting, editing, hints, problems, layout, coming_back, running):
        folder = Path(tempfile.mkdtemp(prefix="cuffscript_ide_test_"))
        timer = threading.Timer(LIMIT, give_up, [test.__name__])
        timer.daemon = True
        timer.start()
        test(folder)
        timer.cancel()
        for _ in range(20):  # a program that was stopped a moment ago may still hold its folder on Windows
            shutil.rmtree(folder, ignore_errors=True)
            if not folder.exists():
                break
            time.sleep(0.1)
        check(not folder.exists(), "the folder of the test is gone")
    print("failed: %d" % failures if failures else "all passed", flush=True)
    os._exit(1 if failures else 0)


if __name__ == "__main__":
    main()
