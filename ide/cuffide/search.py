"""Search in Files."""

import os
import queue
import re
import threading
import tkinter as tk
from pathlib import Path

from .files import resolve_path
from .language import tk_column
from .text_search import SEARCH_LIMIT, compile_search, search_files


class SearchMixin:
    def _init_search(self):
        self.search_job = None
        self.search_token = 0
        self.search_cancel = None
        self.search_queue = queue.Queue()
        self.search_poll_job = None
        self.search_items = {}
        self.search_counts = (0, 0)

    def _build_search_panel(self):
        panel = tk.Frame(self.sidebar, background="#f3f3f3")
        self.search_panel = panel
        self._side_header(panel, "Search", "Clear", self.clear_search)

        form = tk.Frame(panel, background="#f3f3f3")
        form.pack(side=tk.TOP, fill=tk.X, padx=10, pady=(8, 2))
        self.search_query = tk.StringVar()
        self.search_files = tk.StringVar()
        self.search_options = {"case": False, "word": False, "regex": False}
        row = tk.Frame(form, background="#f3f3f3")
        row.pack(side=tk.TOP, fill=tk.X)
        self.search_entry = tk.Entry(
            row,
            width=1,
            textvariable=self.search_query,
            relief=tk.FLAT,
            borderwidth=0,
            highlightthickness=1,
        )
        self.search_entry.pack(side=tk.LEFT, fill=tk.X, expand=True, ipady=3)
        self.search_toggles = {}
        for key, text in (("case", "Aa"), ("word", "ab"), ("regex", ".*")):
            label = tk.Label(row, text=text, padx=4, pady=2, cursor="hand2")
            label.pack(side=tk.LEFT, padx=(3, 0))
            label.bind("<Button-1>", lambda event, k=key: self.toggle_search_option(k))
            self.search_toggles[key] = label
        files_row = tk.Frame(form, background="#f3f3f3")
        files_row.pack(side=tk.TOP, fill=tk.X, pady=(6, 0))
        tk.Label(files_row, text="Files", width=5, anchor="w").pack(side=tk.LEFT)
        self.search_files_entry = tk.Entry(
            files_row,
            width=1,
            textvariable=self.search_files,
            relief=tk.FLAT,
            borderwidth=0,
            highlightthickness=1,
        )
        self.search_files_entry.pack(side=tk.LEFT, fill=tk.X, expand=True, ipady=2)
        self.search_status = tk.Label(panel, text="", anchor="w", justify=tk.LEFT)
        self.search_status.pack(side=tk.TOP, fill=tk.X, padx=12, pady=(6, 4))
        self.search_status_state = ("", False)
        panel.bind(
            "<Configure>",
            lambda event: self.search_status.configure(
                wraplength=max(80, event.width - 24)
            ),
        )
        holder, self.search_tree = self._make_result_tree(panel)
        holder.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        self.search_tree.bind("<ButtonRelease-1>", self.on_search_click)
        self.search_tree.bind("<Return>", self.on_search_return)
        for entry in (self.search_entry, self.search_files_entry):
            entry.bind("<Return>", self.start_search)
            entry.bind("<Down>", self.focus_search_results)
            entry.bind("<Escape>", lambda event: self.editor.focus_set())
        self.search_query.trace_add("write", lambda *args: self.schedule_search())
        self.search_files.trace_add("write", lambda *args: self.schedule_search())
        self._refresh_search_toggles()

    def _refresh_search_toggles(self):
        dark = self.theme == "dark"
        panel = "#252526" if dark else "#f3f3f3"
        for key, label in self.search_toggles.items():
            if self.search_options[key]:
                label.configure(
                    background="#094771" if dark else "#d6e6f7",
                    foreground="#ffffff" if dark else "#1f1f1f",
                )
            else:
                label.configure(
                    background=panel, foreground="#a0a0a0" if dark else "#6f6f6f"
                )

    def toggle_search_option(self, key):
        self.search_options[key] = not self.search_options[key]
        self._refresh_search_toggles()
        self.start_search()

    def _set_search_status(self, text, error=False):
        self.search_status_state = (text, error)
        dark = self.theme == "dark"
        self.search_status.configure(
            text=text,
            foreground=(
                ("#f48771" if dark else "#c4262e")
                if error
                else ("#a0a0a0" if dark else "#6f6f6f")
            ),
        )

    def search_in_files(self, event=None):
        selected = ""
        try:
            if self.editor.tag_ranges("sel"):
                selected = self.editor.get("sel.first", "sel.last")
        except tk.TclError:
            selected = ""
        if selected and "\n" not in selected and len(selected) <= 200:
            self.search_query.set(selected)
            self.start_search()
        self.show_side_panel("search")
        self.search_entry.select_range(0, tk.END)
        return "break"

    def clear_search(self):
        self.search_query.set("")
        self.start_search()
        self.search_entry.focus_set()

    def focus_search_results(self, event=None):
        children = self.search_tree.get_children()
        if children:
            self.search_tree.focus_set()
            self.search_tree.selection_set(children[0])
            self.search_tree.focus(children[0])
        return "break"

    def schedule_search(self):
        if self.search_job is not None:
            try:
                self.root.after_cancel(self.search_job)
            except tk.TclError:
                pass
        self.search_job = self.root.after(350, self.start_search)

    def _search_snapshot(self):
        open_texts, untitled = {}, []
        for doc in self.docs:
            text = doc.editor.get("1.0", "end-1c")
            if doc.path is None:
                if text:
                    untitled.append((doc, self._display_name(doc), text))
            else:
                open_texts[os.path.normcase(str(doc.path))] = (doc.path, text)
        return open_texts, untitled

    def _search_worker(
        self, token, root, regex, patterns, open_texts, untitled, cancel
    ):
        state = {"truncated": False}
        try:
            for item in search_files(
                root,
                regex,
                patterns,
                open_texts,
                untitled,
                cancel,
                SEARCH_LIMIT,
                state,
            ):
                if cancel.is_set():
                    return
                self.search_queue.put(("hits", token, item))
            self.search_queue.put(("done", token, state))
        except Exception as exc:
            self.search_queue.put(("error", token, str(exc)))

    def _cancel_search(self):
        if self.search_cancel is not None:
            self.search_cancel.set()
            self.search_cancel = None
        if self.search_poll_job is not None:
            try:
                self.root.after_cancel(self.search_poll_job)
            except tk.TclError:
                pass
            self.search_poll_job = None

    def _clear_search_results(self):
        self.search_tree.delete(*self.search_tree.get_children())
        self.search_items = {}
        self.search_counts = (0, 0)

    def start_search(self, event=None):
        if self.search_job is not None:
            try:
                self.root.after_cancel(self.search_job)
            except tk.TclError:
                pass
            self.search_job = None
        self._cancel_search()
        self._clear_search_results()
        query = self.search_query.get()
        if not query:
            self._set_search_status("")
            return "break"
        try:
            regex = compile_search(query, **self.search_options)
        except re.error as exc:
            self._set_search_status(f"Invalid regular expression: {exc}", error=True)
            return "break"
        open_texts, untitled = self._search_snapshot()
        self.search_token += 1
        cancel = threading.Event()
        self.search_cancel = cancel
        threading.Thread(
            target=self._search_worker,
            args=(
                self.search_token,
                self.folder,
                regex,
                self.search_files.get(),
                open_texts,
                untitled,
                cancel,
            ),
            daemon=True,
        ).start()
        self._set_search_status("Searching…")
        self.search_poll_job = self.root.after(30, self._poll_search)
        return "break"

    def _poll_search(self):
        self.search_poll_job = None
        finished = False
        try:
            for _ in range(300):
                kind, token, payload = self.search_queue.get_nowait()
                if token != self.search_token:
                    continue
                if kind == "hits":
                    self._add_search_file(*payload)
                elif kind == "done":
                    self._finish_search(payload)
                    finished = True
                    break
                else:
                    self._set_search_status(f"Search failed: {payload}", error=True)
                    finished = True
                    break
        except queue.Empty:
            pass
        if not finished:
            matches, files = self.search_counts
            if matches:
                self._set_search_status(f"{matches} results in {files} files…")
            self.search_poll_job = self.root.after(40, self._poll_search)

    def _finish_search(self, state):
        matches, files = self.search_counts
        if not matches:
            self._set_search_status("No results")
            return
        text = f"{matches} result{'s' if matches != 1 else ''} in {files} file{'s' if files != 1 else ''}"
        if state.get("truncated"):
            text += f" (first {matches} shown; narrow the search)"
        self._set_search_status(text)

    def _add_search_file(self, path, doc, rel, hits):
        name = rel.rsplit("/", 1)[-1]
        folder = rel.rsplit("/", 1)[0] if "/" in rel else ""
        label = (
            f"{name}  {folder}  ({len(hits)})" if folder else f"{name}  ({len(hits)})"
        )
        icon = self._icon_for(Path(name), False)
        file_item = self.search_tree.insert(
            "", "end", text=label, image=icon, open=True
        )
        self.search_items[file_item] = ("file", path, doc)
        for line, column, length, preview in hits:
            item = self.search_tree.insert(file_item, "end", text=f"{line}:  {preview}")
            self.search_items[item] = ("match", path, doc, line, column, length)
        matches, files = self.search_counts
        self.search_counts = (matches + len(hits), files + 1)

    def on_search_click(self, event):
        item = self.search_tree.identify_row(event.y)
        if not item:
            return
        if "indicator" in str(self.search_tree.identify("element", event.x, event.y)):
            return
        self.search_tree.selection_set(item)
        self.open_search_item(item)

    def on_search_return(self, event=None):
        selection = self.search_tree.selection()
        if selection:
            self.open_search_item(selection[0])
        return "break"

    def open_search_item(self, item):
        info = self.search_items.get(item)
        if info is None:
            return
        if info[0] == "file":
            opened = bool(self.search_tree.item(item, "open"))
            self.search_tree.item(item, open=not opened)
            return
        _kind, path, doc, line, column, length = info
        if doc is not None:
            if doc not in self.docs:
                self.status_var.set("That document has been closed")
                return
            self.select_document(doc)
        else:
            self.load_file(path)
            current = self.doc
            if (
                current is None
                or current.path is None
                or os.path.normcase(str(current.path))
                != os.path.normcase(str(resolve_path(path)))
            ):
                return
        self._select_range(line, column, length)

    def _select_range(self, line, column, length):
        editor = self.editor
        text = editor.get(f"{line}.0", f"{line}.end")
        start = f"{line}.{tk_column(text, column)}"
        end = f"{line}.{tk_column(text, column + length)}"
        editor.tag_remove("sel", "1.0", tk.END)
        editor.tag_add("sel", start, end)
        editor.mark_set(tk.INSERT, end)
        editor.see(start)
        editor.focus_set()
        self.update_status()
