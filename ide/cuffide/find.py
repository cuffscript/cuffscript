"""Find and Replace."""

import re
import sys
import tkinter as tk
from tkinter import ttk

from .language import line_index


class FindMixin:
    MAX_FIND_MATCHES = 5000
    FIND_BAR_BG = "#f3f3f3"
    FIND_MATCH_BG = "#fff3b0"
    FIND_CURRENT_BG = "#ffb86b"
    FIND_ERROR_BG = "#fde7e9"

    def _init_find(self):
        self.find_visible = False
        self.replace_visible = False
        self.find_matches = []
        self.find_truncated = False
        self.find_job = None

    def _build_find_bar(self, parent):
        background = self.FIND_BAR_BG
        self.find_var = tk.StringVar()
        self.replace_var = tk.StringVar()
        self.find_case = tk.BooleanVar(value=False)
        self.find_word = tk.BooleanVar(value=False)
        self.find_regex = tk.BooleanVar(value=False)
        self.find_count_var = tk.StringVar()

        # Labels have no theme-aware default colour: set it so the recolouring in apply_theme
        # (which maps #24292f to the dark foreground) also reaches them.
        label_color = (
            "#d4d4d4" if getattr(self, "theme", "light") == "dark" else "#24292f"
        )
        self.find_bar = tk.Frame(parent, background=background)
        tk.Frame(self.find_bar, height=1, background="#d8d8d8").pack(
            side=tk.BOTTOM, fill=tk.X
        )
        top = tk.Frame(self.find_bar, background=background)
        top.pack(side=tk.TOP, fill=tk.X, padx=8, pady=(6, 5))
        tk.Label(
            top,
            text="Find",
            width=6,
            anchor="w",
            background=background,
            foreground=label_color,
        ).pack(side=tk.LEFT)
        self.find_entry = self._make_find_entry(top, self.find_var)
        self.find_entry.pack(side=tk.LEFT, ipady=2)
        tk.Label(
            top,
            textvariable=self.find_count_var,
            width=9,
            anchor="w",
            background=background,
            foreground="#6f6f6f",
        ).pack(side=tk.LEFT, padx=(8, 4))
        for text, variable in (
            ("Aa", self.find_case),
            ("Word", self.find_word),
            (".*", self.find_regex),
        ):
            ttk.Checkbutton(
                top,
                text=text,
                variable=variable,
                style="Toolbutton",
                command=self.refresh_find,
            ).pack(side=tk.LEFT, padx=1)
        ttk.Button(
            top, text="Previous", width=8, command=lambda: self.find_step(-1)
        ).pack(side=tk.LEFT, padx=(8, 2))
        ttk.Button(top, text="Next", width=6, command=lambda: self.find_step(1)).pack(
            side=tk.LEFT
        )
        close = tk.Label(
            top,
            text="✕",
            background=background,
            foreground="#6f6f6f",
            padx=6,
            cursor="hand2",
        )
        close.pack(side=tk.RIGHT)
        close.bind("<Button-1>", lambda event: self.close_find_bar())

        self.replace_row = tk.Frame(self.find_bar, background=background)
        tk.Label(
            self.replace_row,
            text="Replace",
            width=6,
            anchor="w",
            background=background,
            foreground=label_color,
        ).pack(side=tk.LEFT)
        self.replace_entry = self._make_find_entry(self.replace_row, self.replace_var)
        self.replace_entry.pack(side=tk.LEFT, ipady=2)
        ttk.Button(self.replace_row, text="Replace", command=self.replace_current).pack(
            side=tk.LEFT, padx=(8, 2)
        )
        ttk.Button(self.replace_row, text="Replace All", command=self.replace_all).pack(
            side=tk.LEFT
        )

        self.find_var.trace_add("write", lambda *args: self.refresh_find())
        modifier = "Command" if sys.platform == "darwin" else "Control"
        for entry in (self.find_entry, self.replace_entry):
            entry.bind("<Escape>", lambda event: self.close_find_bar())
            entry.bind(f"<{modifier}-f>", lambda event: self.open_find_bar(False))
            entry.bind(f"<{modifier}-h>", lambda event: self.open_find_bar(True))
            entry.bind("<F3>", lambda event: self.find_step(1))
            entry.bind("<Shift-F3>", lambda event: self.find_step(-1))
            if sys.platform != "darwin":
                entry.bind(
                    "<Control-a>", lambda event: self._select_entry_text(event.widget)
                )
        self.find_entry.bind("<Return>", lambda event: self.find_step(1))
        self.find_entry.bind("<KP_Enter>", lambda event: self.find_step(1))
        self.find_entry.bind("<Shift-Return>", lambda event: self.find_step(-1))
        self.replace_entry.bind("<Return>", lambda event: self.replace_current())
        self.replace_entry.bind("<KP_Enter>", lambda event: self.replace_current())

    def _make_find_entry(self, parent, variable):
        return tk.Entry(
            parent,
            textvariable=variable,
            width=30,
            relief=tk.FLAT,
            background="#ffffff",
            foreground="#24292f",
            insertbackground="#24292f",
            highlightthickness=1,
            highlightbackground="#c8c8c8",
            highlightcolor=self.TAB_ACCENT,
        )

    @staticmethod
    def _select_entry_text(entry):
        entry.select_range(0, tk.END)
        entry.icursor(tk.END)
        return "break"

    def _find_pattern(self):
        query = self.find_var.get()
        if not query:
            return None, ""
        body = query if self.find_regex.get() else re.escape(query)
        if self.find_word.get():
            body = r"(?<!\w)(?:" + body + r")(?!\w)"
        flags = re.MULTILINE | (0 if self.find_case.get() else re.IGNORECASE)
        try:
            return re.compile(body, flags), ""
        except re.error as exc:
            return None, str(exc)

    @staticmethod
    def _collect_matches(pattern, text, limit=None):
        found = []
        for match in pattern.finditer(text):
            if match.end() > match.start():
                found.append(match)
                if limit is not None and len(found) >= limit:
                    break
        return found

    def _text_offset(self, index):
        return len(self.editor.get("1.0", index))

    def _selection_offsets(self):
        try:
            return self._text_offset("sel.first"), self._text_offset("sel.last")
        except tk.TclError:
            return None

    def _update_find_count(self, current=None):
        total = f"{len(self.find_matches)}{'+' if self.find_truncated else ''}"
        self.find_count_var.set(
            f"{current + 1}/{total}" if current is not None else f"{total} matches"
        )

    def schedule_find_refresh(self):
        if self.find_job is not None:
            try:
                self.root.after_cancel(self.find_job)
            except tk.TclError:
                pass
        self.find_job = self.root.after(200, lambda: self.refresh_find(jump=False))

    def refresh_find(self, jump=True):
        if self.find_job is not None:
            try:
                self.root.after_cancel(self.find_job)
            except tk.TclError:
                pass
            self.find_job = None
        if not self.find_visible or self.doc is None:
            return
        editor = self.editor
        editor.tag_remove("search_match", "1.0", tk.END)
        editor.tag_remove("search_current", "1.0", tk.END)
        self.find_matches = []
        self.find_truncated = False
        pattern, error = self._find_pattern()
        if pattern is None:
            self.find_count_var.set("Invalid regex" if error else "")
            self.find_entry.configure(
                background=self.FIND_ERROR_BG if error else "#ffffff"
            )
            return
        text = editor.get("1.0", "end-1c")
        found = self._collect_matches(pattern, text, self.MAX_FIND_MATCHES + 1)
        self.find_truncated = len(found) > self.MAX_FIND_MATCHES
        self.find_matches = [
            (match.start(), match.end()) for match in found[: self.MAX_FIND_MATCHES]
        ]
        index = line_index(text)
        pairs = [index(offset) for span in self.find_matches for offset in span]
        for first in range(0, len(pairs), 2000):
            editor.tag_add("search_match", *pairs[first : first + 2000])
        if not self.find_matches:
            self.find_count_var.set("No results")
            self.find_entry.configure(background=self.FIND_ERROR_BG)
            return
        self.find_entry.configure(background="#ffffff")
        if jump:
            selection = self._selection_offsets()
            reference = selection[0] if selection else self._text_offset(tk.INSERT)
            index = next(
                (
                    i
                    for i, (start, _end) in enumerate(self.find_matches)
                    if start >= reference
                ),
                0,
            )
            self._select_match(index)
        else:
            self._update_find_count()

    def _select_match(self, index):
        start, end = self.find_matches[index]
        editor = self.editor
        first, last = f"1.0+{start}c", f"1.0+{end}c"
        editor.tag_remove("search_current", "1.0", tk.END)
        editor.tag_add("search_current", first, last)
        editor.tag_remove("sel", "1.0", tk.END)
        editor.tag_add("sel", first, last)
        editor.mark_set(tk.INSERT, last)
        editor.see(first)
        self._update_find_count(index)
        self.update_status()

    def find_step(self, direction):
        if not self.find_visible:
            self.open_find_bar(False)
            return "break"
        self.refresh_find(jump=False)
        matches = self.find_matches
        if not matches:
            self.status_var.set("No search results")
            return "break"
        selection = self._selection_offsets()
        wrapped = False
        if direction >= 0:
            reference = selection[1] if selection else self._text_offset(tk.INSERT)
            index = next(
                (i for i, (start, _end) in enumerate(matches) if start >= reference),
                None,
            )
            if index is None:
                index, wrapped = 0, True
        else:
            reference = selection[0] if selection else self._text_offset(tk.INSERT)
            index = next(
                (
                    i
                    for i in range(len(matches) - 1, -1, -1)
                    if matches[i][1] <= reference
                ),
                None,
            )
            if index is None:
                index, wrapped = len(matches) - 1, True
        self._select_match(index)
        if wrapped:
            self.status_var.set(
                "Wrapped to the beginning" if direction >= 0 else "Wrapped to the end"
            )
        return "break"

    def _expand_replacement(self, match):
        replacement = self.replace_var.get()
        if not self.find_regex.get():
            return replacement
        try:
            return match.expand(replacement)
        except (re.error, IndexError) as exc:
            raise ValueError(f"Invalid replacement: {exc}")

    def replace_current(self):
        pattern, _error = self._find_pattern()
        if pattern is None:
            return "break"
        editor = self.editor
        selection = self._selection_offsets()
        if selection:
            match = pattern.match(editor.get("1.0", "end-1c"), selection[0])
            if (
                match
                and (match.start(), match.end()) == selection
                and match.end() > match.start()
            ):
                try:
                    replacement = self._expand_replacement(match)
                except ValueError as exc:
                    self.status_var.set(str(exc))
                    return "break"
                first = f"1.0+{match.start()}c"

                def apply():
                    editor.delete(first, f"1.0+{match.end()}c")
                    editor.insert(first, replacement)

                self._edit_as_one_step(apply)
                editor.tag_remove("sel", "1.0", tk.END)
                editor.mark_set(tk.INSERT, f"{first}+{len(replacement)}c")
        return self.find_step(1)

    def replace_all(self):
        pattern, _error = self._find_pattern()
        if pattern is None:
            return "break"
        editor = self.editor
        text = editor.get("1.0", "end-1c")
        found = self._collect_matches(pattern, text)
        if not found:
            self.status_var.set("Nothing to replace")
            return "break"
        try:
            replacements = [self._expand_replacement(match) for match in found]
        except ValueError as exc:
            self.status_var.set(str(exc))
            return "break"

        index = line_index(text)

        def apply():
            # Last match first, so the positions of the earlier ones stay valid.
            for match, replacement in zip(reversed(found), reversed(replacements)):
                first = index(match.start())
                editor.delete(first, index(match.end()))
                editor.insert(first, replacement)

        self._edit_as_one_step(apply)
        editor.tag_remove("sel", "1.0", tk.END)
        self.refresh_find(jump=False)
        self.status_var.set(f"Replaced {len(found)} matches")
        return "break"

    def open_find_bar(self, replace=False):
        editor = self.editor
        selection = editor.tag_ranges("sel")
        current = editor.tag_ranges("search_current")
        is_find_result = (
            bool(selection)
            and bool(current)
            and (
                (str(selection[0]), str(selection[1]))
                == (str(current[0]), str(current[1]))
            )
        )
        if selection and not is_find_result:
            selected = editor.get("sel.first", "sel.last")
            if selected and "\n" not in selected and len(selected) <= 200:
                self.find_var.set(
                    re.escape(selected) if self.find_regex.get() else selected
                )
        if not self.find_visible:
            self.find_bar.pack(side=tk.TOP, fill=tk.X, before=self.doc_container)
            self.find_visible = True
        if replace and not self.replace_visible:
            self.replace_row.pack(side=tk.TOP, fill=tk.X, padx=8, pady=(0, 5))
            self.replace_visible = True
        self.find_entry.focus_set()
        self._select_entry_text(self.find_entry)
        self.refresh_find(jump=True)
        return "break"

    def close_find_bar(self):
        if not self.find_visible:
            return None
        self.find_bar.pack_forget()
        self.find_visible = False
        if self.find_job is not None:
            try:
                self.root.after_cancel(self.find_job)
            except tk.TclError:
                pass
            self.find_job = None
        for doc in self.docs:
            doc.editor.tag_remove("search_match", "1.0", tk.END)
            doc.editor.tag_remove("search_current", "1.0", tk.END)
        self.find_matches = []
        self.editor.focus_set()
        return "break"

    def find_text(self):
        return self.open_find_bar(False)

    def find_next(self, event=None, from_start=False):
        return self.find_step(1)

    def find_previous(self, event=None):
        return self.find_step(-1)

    def replace_text(self, event=None):
        return self.open_find_bar(True)
