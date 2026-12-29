"""Autocomplete, and Insert in the menu of the right mouse button."""

import re
import tkinter as tk

from .functions import FUNCTIONS
from .language import KEYWORDS, METHODS, TYPE_NAMES, blank_literals, is_ident_part
from .program import describe, find_constructor, loaded_libraries, shorten


class CompletionMixin:
    MENU_ROWS = 24  # a menu does not scroll everywhere, so a longer one goes on in the next column

    def autocomplete(self, event=None):
        before = self.editor.get("insert linestart", tk.INSERT)
        match = re.search(r"(\.?)([A-Za-z_][A-Za-z_0-9]*)$", before)
        if not match:
            return "break"
        prefix = match.group(2)
        functions, classes = self._declared()
        if match.group(1):
            words = set(METHODS).union(*(methods for _parent, methods in classes.values()))
        else:
            words = KEYWORDS | TYPE_NAMES | set(FUNCTIONS) | set(functions) | set(classes)
        candidates = sorted(
            word for word in words if word.startswith(prefix) and word != prefix
        )
        if not candidates:
            self.status_var.set("No autocomplete suggestions")
            return "break"
        menu = tk.Menu(self.root, tearoff=False)
        self.completion_menu = menu
        for number, candidate in enumerate(candidates):
            menu.add_command(
                label=candidate,
                columnbreak=number > 0 and number % self.MENU_ROWS == 0,
                command=lambda value=candidate: self._insert_completion(value, prefix),
            )
        x = self.editor.winfo_rootx() + self.editor.winfo_width() // 3
        y = self.editor.winfo_rooty() + self.editor.winfo_height() // 3
        try:
            bbox = self.editor.bbox(tk.INSERT)
            if bbox:
                x = self.editor.winfo_rootx() + bbox[0]
                y = self.editor.winfo_rooty() + bbox[1] + bbox[3]
        except tk.TclError:
            pass
        menu.tk_popup(x, y)
        return "break"

    def _insert_completion(self, value, prefix):
        self.editor.insert(tk.INSERT, value[len(prefix) :])
        self.editor.focus_set()

    def _menu_entry(self, menu, label, command):
        count = (menu.index(tk.END) if menu.index(tk.END) is not None else -1) + 1
        menu.add_command(label=label, command=command, columnbreak=count > 0 and count % self.MENU_ROWS == 0)

    def _build_insert_menu(self, parent):
        menu = tk.Menu(parent, tearoff=False)
        self.file_menu_entries = tk.Menu(menu, tearoff=False)
        menu.add_cascade(label="From This File", menu=self.file_menu_entries)
        menu.add_separator()
        for label, words in (("Keyword", KEYWORDS), ("Type", TYPE_NAMES)):
            words_menu = tk.Menu(menu, tearoff=False)
            for word in sorted(words):
                self._menu_entry(words_menu, word, lambda value=word: self.insert_word(value))
            menu.add_cascade(label=label, menu=words_menu)
        menu.add_separator()
        by_library = {}
        for name in sorted(FUNCTIONS):
            by_library.setdefault(FUNCTIONS[name][0], []).append(name)
        for library in sorted(by_library):
            functions = tk.Menu(menu, tearoff=False)
            for name in by_library[library]:
                parameters = FUNCTIONS[name][1]
                self._menu_entry(
                    functions,
                    name + parameters,
                    lambda n=name, p=parameters, lib=library: self.insert_call(n, p, lib),
                )
            menu.add_cascade(label=f"DLC:{library}" if library else "Built-in Function", menu=functions)
        return menu

    def _fill_file_menu(self):
        menu = self.file_menu_entries
        menu.delete(0, tk.END)
        functions, classes = self._declared()
        entries = dict(functions)
        entries.update((name, find_constructor(name, classes)) for name in classes)
        for name in sorted(entries)[: self.MENU_ROWS * 8]:
            parameters = describe(entries[name])[0]
            self._menu_entry(
                menu,
                name + shorten(parameters, 60),
                lambda n=name, p=parameters: self.insert_call(n, p),
            )
        self.insert_menu.entryconfigure("From This File", state=tk.NORMAL if entries else tk.DISABLED)

    def _insert_text(self, before, after=""):
        """Puts `before` and `after` around the selection, or at the cursor, and the cursor between them."""
        editor = self.editor
        selected = ""
        if editor.tag_ranges("sel"):
            selected = editor.get("sel.first", "sel.last")
            editor.mark_set(tk.INSERT, "sel.first")
            editor.delete("sel.first", "sel.last")
        if is_ident_part(editor.get("insert-1c", tk.INSERT)):
            before = " " + before
        editor.insert(tk.INSERT, before + selected + after)
        editor.mark_set(tk.INSERT, f"insert-{len(after)}c")

    def insert_word(self, word):
        if self.editor.tag_ranges("sel"):
            self.editor.tag_remove("sel", "1.0", tk.END)
        self._edit_as_one_step(lambda: self._insert_text(word))
        self.editor.see(tk.INSERT)
        self.editor.focus_set()

    def insert_call(self, name, parameters, library=""):
        """`name()` with the cursor inside, around the selection when there is one, and the `use` of its library."""
        added = None

        def apply():
            nonlocal added
            self._insert_text(name + "(", ")")
            if parameters == "()":
                self.editor.mark_set(tk.INSERT, "insert+1c")
            added = self._add_library(library)

        self._edit_as_one_step(apply)
        self.editor.see(tk.INSERT)
        self.editor.focus_set()
        if added:
            self.status_var.set(f"Added 'use DLC:{library}' at line {added}")
        if parameters != "()":
            self.root.after_idle(self.update_hint, True)

    def _add_library(self, library):
        """Adds `use DLC:library` below the `use` lines the file begins with, or above its first statement. Gives the
        line, or None when the library is loaded already."""
        source = self.editor.get("1.0", "end-1c")
        if not library or library in loaded_libraries(source):
            return None
        target = None
        for number, line in enumerate(blank_literals(source).split("\n"), 1):
            if re.match(r"use\b", line) and not re.search(r"\bdo[ \t]*:", line):  # one with an `or_else` goes on below
                target = number + 1
            elif line.strip():
                target = target or number
                break
        target = target or 1
        self.editor.insert(f"{target}.0", f"use DLC:{library}\n")
        return target
