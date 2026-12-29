"""The open files: their tabs, reading and saving them."""

import codecs
import os
import sys
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

from .files import disk_stamp, write_file


class Document:
    def __init__(self):
        self.frame = None
        self.editor = None
        self.line_numbers = None
        self.vertical_scrollbar = None
        self.horizontal_scrollbar = None
        self.path = None
        self.dirty = False
        self.line_ending = "\n"
        self.has_bom = False
        self.gutter_anchor = None
        self.disk_stamp = None
        self.numbered_lines = 0
        self.untitled_number = 0
        self.tab = None
        self.tab_accent = None
        self.tab_title = None
        self.tab_close = None
        self.problems = []
        self.checked_key = None
        self.check_token = 0


class DocumentsMixin:
    MAX_OPEN_BYTES = 8_000_000
    LARGE_FILE_CHARS = 1_500_000

    def _init_documents(self):
        self.doc = None
        self.docs = []
        self.tab_drag = None

    def _free_number(self):
        """The first number that no tab without a file has."""
        used = {doc.untitled_number for doc in self.docs if doc.path is None}
        return next(number for number in range(1, len(used) + 2) if number not in used)

    def _create_document(self):
        doc = Document()
        doc.untitled_number = self._free_number()

        dark = self.theme == "dark"
        editor_background = "#1e1e1e" if dark else "#ffffff"
        editor_foreground = "#d4d4d4" if dark else "#24292f"
        doc.frame = tk.Frame(self.doc_container, background=editor_background)
        font = (self.font_family, self.font_size)
        # The gutter must have exactly the editor's vertical metrics (same pady, no focus ring, and
        # the same height as the editor, which loses a scrollbar's height at the bottom). Scroll
        # positions are fractions of the total height, so any difference grows with the file.
        gutter_holder = tk.Frame(doc.frame, background=editor_background)
        gutter_holder.pack(side=tk.LEFT, fill=tk.Y)
        gutter_spacer = tk.Frame(
            gutter_holder, background="#252526" if dark else "#f2f3f5"
        )
        gutter_spacer.pack(side=tk.BOTTOM, fill=tk.X)
        doc.line_numbers = tk.Text(
            gutter_holder,
            width=4,
            padx=8,
            pady=8,
            highlightthickness=0,
            takefocus=False,
            borderwidth=0,
            background="#252526" if dark else "#f2f3f5",
            foreground="#858585" if dark else "#9299a3",
            state=tk.DISABLED,
            font=font,
            wrap=tk.NONE,
            cursor="arrow",
        )
        doc.line_numbers.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        doc.gutter_spacer = gutter_spacer

        text_frame = tk.Frame(doc.frame, background=editor_background)
        text_frame.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)

        doc.horizontal_scrollbar = ttk.Scrollbar(
            text_frame, orient=tk.HORIZONTAL, style="IDE.Horizontal.TScrollbar"
        )
        doc.vertical_scrollbar = ttk.Scrollbar(
            doc.frame,
            orient=tk.VERTICAL,
            command=lambda *args, d=doc: self.sync_scroll(d, *args),
            style="IDE.Vertical.TScrollbar",
        )
        doc.editor = tk.Text(
            text_frame,
            wrap=tk.NONE,
            font=font,
            undo=True,
            autoseparators=True,
            maxundo=500,
            borderwidth=0,
            highlightthickness=0,
            padx=8,
            pady=8,
            background=editor_background,
            foreground=editor_foreground,
            insertbackground=editor_foreground,
            selectbackground="#264f78" if dark else "#cce5ff",
            selectforeground="#ffffff" if dark else "#172b4d",
            yscrollcommand=lambda first, last, d=doc: self.on_editor_scroll(
                d, first, last
            ),
            xscrollcommand=doc.horizontal_scrollbar.set,
            tabs=(self._tab_width(),),
        )
        doc.editor.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        doc.horizontal_scrollbar.configure(command=doc.editor.xview)
        doc.horizontal_scrollbar.pack(side=tk.BOTTOM, fill=tk.X)
        doc.horizontal_scrollbar.update_idletasks()
        gutter_spacer.configure(height=doc.horizontal_scrollbar.winfo_reqheight())
        doc.vertical_scrollbar.pack(side=tk.RIGHT, fill=tk.Y)
        self._configure_syntax_tags(doc.editor)
        doc.editor.bind("<Button-3>", self.show_editor_menu)
        if sys.platform == "darwin":
            doc.editor.bind("<Button-2>", self.show_editor_menu)
            doc.editor.bind("<Control-Button-1>", self.show_editor_menu)

        idle = self.TAB_BAR_BG
        doc.tab = tk.Frame(self.tab_strip, background=idle, cursor="hand2")
        doc.tab_accent = tk.Frame(doc.tab, height=2, background=idle)
        doc.tab_accent.pack(side=tk.TOP, fill=tk.X)
        doc.tab_title = tk.Label(doc.tab, background=idle, pady=5)
        doc.tab_title.pack(side=tk.LEFT, padx=(10, 2))
        doc.tab_close = tk.Label(doc.tab, text="×", background=idle, padx=5)
        doc.tab_close.pack(side=tk.LEFT, padx=(0, 5))
        middle_button = "<Button-3>" if sys.platform == "darwin" else "<Button-2>"
        for widget in (doc.tab, doc.tab_accent, doc.tab_title):
            widget.bind("<Button-1>", lambda event, d=doc: self.press_tab(d, event))
            widget.bind("<B1-Motion>", lambda event, d=doc: self.drag_tab(d, event))
            widget.bind(
                "<ButtonRelease-1>", lambda event, d=doc: self.release_tab(d, event)
            )
            widget.bind(middle_button, lambda event, d=doc: self.close_document(d))
        doc.tab_close.bind("<Button-1>", lambda event, d=doc: self.close_document(d))
        doc.tab_close.bind(
            "<Enter>", lambda event, d=doc: d.tab_close.configure(text="×")
        )
        doc.tab_close.bind("<Leave>", lambda event, d=doc: self._refresh_tab(d))
        doc.tab.bind("<Configure>", self.update_tab_scroll_region)
        doc.tab.pack(side=tk.LEFT, padx=(0, 1))

        self.docs.append(doc)
        self._bind_editor(doc)
        self._refresh_tab(doc)
        self.update_tab_scroll_region()
        return doc

    def update_tab_scroll_region(self, event=None):
        if not hasattr(self, "tab_canvas"):
            return
        content_width = sum(doc.tab.winfo_reqwidth() + 2 for doc in self.docs)
        canvas_width = self.tab_canvas.winfo_width()
        scroll_width = max(content_width, canvas_width)
        content_height = max(34, self.tab_strip.winfo_reqheight())
        self.tab_canvas.itemconfigure(self.tab_window, width=scroll_width)
        self.tab_canvas.configure(scrollregion=(0, 0, scroll_width, content_height))
        overflowing = content_width > canvas_width > 1
        if overflowing and not self.tab_scrollbar.winfo_ismapped():
            self.tab_scrollbar.pack(side=tk.BOTTOM, fill=tk.X)
        elif not overflowing and self.tab_scrollbar.winfo_ismapped():
            self.tab_scrollbar.pack_forget()

    def scroll_tabs(self, event):
        if getattr(event, "num", None) == 4:
            amount = -3
        elif getattr(event, "num", None) == 5:
            amount = 3
        else:
            amount = -int(event.delta / 120) if event.delta else 0
            if amount == 0 and event.delta:
                amount = -1 if event.delta > 0 else 1
        self.tab_canvas.xview_scroll(amount, "units")
        return "break"

    def press_tab(self, doc, event):
        self.tab_drag = {"doc": doc, "x0": event.x_root, "active": False}
        self.select_document(doc)

    def drag_tab(self, doc, event):
        state = self.tab_drag
        if not state or state["doc"] is not doc or doc not in self.docs:
            return
        if not state["active"]:
            if abs(event.x_root - state["x0"]) < 6:
                return
            state["active"] = True
            self._set_tab_cursor(doc, "fleur")
        self._reorder_tab_to(doc, event.x_root - self.tab_strip.winfo_rootx())
        left = self.tab_canvas.winfo_rootx()
        if event.x_root < left + 24:
            self.tab_canvas.xview_scroll(-1, "units")
        elif event.x_root > left + self.tab_canvas.winfo_width() - 24:
            self.tab_canvas.xview_scroll(1, "units")

    def release_tab(self, doc, event=None):
        state, self.tab_drag = self.tab_drag, None
        if state and state["active"] and doc.tab is not None:
            self._set_tab_cursor(doc, "hand2")
            self.update_tab_scroll_region()

    @staticmethod
    def _set_tab_cursor(doc, cursor):
        for widget in (doc.tab, doc.tab_accent, doc.tab_title):
            try:
                widget.configure(cursor=cursor)
            except tk.TclError:
                pass

    def _reorder_tab_to(self, doc, x):
        """Move `doc` past a neighbour once the pointer (strip coordinates) crosses that
        neighbour's centre; tabs are repacked in place."""
        for _ in range(len(self.docs)):
            starts, position = [], 0
            for item in self.docs:
                starts.append(position)
                position += item.tab.winfo_reqwidth() + 1
            index = self.docs.index(doc)
            if index + 1 < len(self.docs):
                right = self.docs[index + 1]
                if x > starts[index + 1] + right.tab.winfo_reqwidth() / 2:
                    self.docs[index], self.docs[index + 1] = right, doc
                    doc.tab.pack(after=right.tab)
                    continue
            if index > 0:
                left = self.docs[index - 1]
                if x < starts[index - 1] + left.tab.winfo_reqwidth() / 2:
                    self.docs[index], self.docs[index - 1] = left, doc
                    doc.tab.pack(before=left.tab)
                    continue
            break

    def _display_name(self, doc):
        if doc.path is not None:
            return doc.path.name
        return (
            "Untitled"
            if doc.untitled_number <= 1
            else f"Untitled {doc.untitled_number}"
        )

    def _refresh_tab(self, doc):
        if doc.tab is None:
            return
        active = doc is self.doc
        background = self.TAB_ACTIVE_BG if active else self.TAB_BAR_BG
        foreground = (
            "#d4d4d4"
            if active and self.theme == "dark"
            else (
                "#222222"
                if active
                else "#a0a0a0" if self.theme == "dark" else "#6f6f6f"
            )
        )
        name = self._display_name(doc)
        if len(name) > 24:
            name = name[:23] + "…"
        try:
            for widget in (doc.tab, doc.tab_title, doc.tab_close):
                widget.configure(background=background)
            doc.tab_accent.configure(
                background=self.TAB_ACCENT if active else self.TAB_BAR_BG
            )
            doc.tab_title.configure(text=name, foreground=foreground)
            doc.tab_close.configure(
                text="●" if doc.dirty else "×", foreground=foreground
            )
        except tk.TclError:
            pass
        if hasattr(self, "tab_canvas"):
            self.update_tab_scroll_region()

    def _find_document(self, path):
        wanted = os.path.normcase(str(path))
        for doc in self.docs:
            if doc.path is not None and os.path.normcase(str(doc.path)) == wanted:
                return doc
        return None

    def select_document(self, doc):
        if doc is self.doc:
            doc.editor.focus_set()
            return
        self.close_hint()
        self.close_problem_tip()
        self.declared_cache = None  # a module may have changed in its own tab
        if self.doc is not None:
            if self.highlight_job is not None:
                try:
                    self.root.after_cancel(self.highlight_job)
                except tk.TclError:
                    pass
                self.highlight_syntax()
            self.doc.frame.pack_forget()
        self.doc = doc
        doc.frame.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        for item in self.docs:
            self._refresh_tab(item)
        self.update_line_numbers()
        self.update_title()
        self.update_status()
        self.schedule_highlight()
        if doc.path is not None and self.folder is not None:
            self.select_in_tree(doc.path)
        if self.find_visible:
            self.refresh_find(jump=False)
        doc.editor.focus_set()

    def cycle_document(self, step):
        if len(self.docs) > 1:
            index = (self.docs.index(self.doc) + step) % len(self.docs)
            self.select_document(self.docs[index])
        return "break"

    def show_tab_menu(self, event=None):
        menu = tk.Menu(self.root, tearoff=False)
        for doc in self.docs:
            label = ("● " if doc.dirty else "") + self._display_name(doc)
            if doc is self.doc:
                label = "✓ " + label
            menu.add_command(label=label, command=lambda d=doc: self.select_document(d))
        x = self.tab_list_button.winfo_rootx()
        y = self.tab_list_button.winfo_rooty() + self.tab_list_button.winfo_height()
        try:
            menu.tk_popup(x, y)
        finally:
            menu.grab_release()
        return "break"

    def confirm_close(self, doc):
        if not doc.dirty:
            return True
        self.select_document(doc)
        answer = messagebox.askyesnocancel(
            "Unsaved Changes",
            f"'{self._display_name(doc)}' has unsaved changes.\nWould you like to save them?",
            parent=self.root,
        )
        if answer is None:
            return False
        if answer:
            return self.save_file()
        return True

    def close_current_document(self):
        return self.close_document(self.doc)

    def close_document(self, doc):
        if doc not in self.docs:
            return "break"
        if not self.confirm_close(doc):
            return "break"
        self.close_hint()
        index = self.docs.index(doc)
        was_active = doc is self.doc
        self.docs.remove(doc)
        if self.last_run_doc is doc:
            self.last_run_doc = None
        if was_active:
            if self.highlight_job is not None:
                try:
                    self.root.after_cancel(self.highlight_job)
                except tk.TclError:
                    pass
                self.highlight_job = None
            self.doc = None
        doc.tab.destroy()
        doc.frame.destroy()
        self._refresh_problems_ui()
        if not self.docs:
            self.select_document(self._create_document())
        elif was_active:
            self.select_document(self.docs[min(index, len(self.docs) - 1)])
        return "break"

    def new_file(self):
        self.select_document(self._create_document())
        return "break"

    def open_file(self):
        paths = filedialog.askopenfilenames(
            parent=self.root,
            filetypes=[("CuffScript Files", "*.cuff"), ("All files", "*")],
        )
        if isinstance(paths, str):
            paths = self.root.tk.splitlist(paths)
        for file_path in paths:
            self.load_file(Path(file_path))
        return "break"

    def open_path(self, path):
        self.load_file(path)

    def load_file(self, path):
        try:
            resolved = path.resolve()
        except OSError:
            resolved = path
        existing = self._find_document(resolved)
        if existing is not None:
            self.select_document(existing)
            return
        try:
            limit = self.MAX_OPEN_BYTES
            if path.stat().st_size > limit:
                raise ValueError(f"File is too large (over {limit // 1_000_000} MB)")
            with open(path, "rb") as file:
                raw = file.read(limit + 1)
            has_bom = raw.startswith(codecs.BOM_UTF8)
            try:
                code = (
                    raw[len(codecs.BOM_UTF8) :].decode("utf-8")
                    if has_bom
                    else raw.decode("utf-8")
                )
            except UnicodeDecodeError:
                raise ValueError(
                    "The file is not valid UTF-8, so it was not opened to avoid damaging it."
                )
            stamp = disk_stamp(path)
        except Exception as exc:
            messagebox.showerror(
                "Open Error", f"Could not open the file.\n{exc}", parent=self.root
            )
            return
        current = self.doc
        reusable = (
            current.path is None
            and not current.dirty
            and not current.editor.get("1.0", "end-1c")
        )
        self.select_document(current if reusable else self._create_document())
        windows = code.count("\r\n")
        self.line_ending = "\r\n" if windows * 2 > code.count("\n") else "\n"
        self.doc.has_bom = has_bom
        self.doc.disk_stamp = stamp
        code = code.replace("\r\n", "\n")
        self.editor.delete("1.0", tk.END)
        self.editor.insert("1.0", code)
        self.editor.mark_set(tk.INSERT, "1.0")
        self.editor.edit_reset()
        self.current_file_path = resolved
        self.editor.edit_modified(False)
        self.dirty = False
        self.update_line_numbers()
        self.update_title()
        self.update_status()
        self.schedule_highlight()
        self.editor.focus_set()
        if self.folder is None:
            self.set_folder(self.current_file_path.parent)
        self.select_in_tree(self.current_file_path, expand=True)

    def save_file(self):
        doc = self.doc
        if doc.path is None:
            return self.save_as_file()
        current = disk_stamp(doc.path)
        if doc.disk_stamp is not None and current != doc.disk_stamp:
            if not messagebox.askyesno(
                "File Changed",
                f"{doc.path.name} was changed outside the IDE since it was opened.\n\n"
                "Overwrite it with the text in this tab?",
                icon="warning",
                parent=self.root,
            ):
                return False
        try:
            write_file(
                doc.path, doc.editor.get("1.0", "end-1c"), doc.line_ending, doc.has_bom
            )
            doc.disk_stamp = disk_stamp(doc.path)
            doc.editor.edit_modified(False)
            doc.dirty = False
            self.update_title()
            self.status_var.set("Saved")
            return True
        except Exception as exc:
            messagebox.showerror(
                "Save Error", f"Could not save the file.\n{exc}", parent=self.root
            )
            return False

    def copy_file_path(self):
        if self.current_file_path is None:
            self.status_var.set("Save the file before copying its path")
            return "break"
        try:
            self.root.clipboard_clear()
            self.root.clipboard_append(str(self.current_file_path))
            self.status_var.set("Copied file path")
        except tk.TclError:
            self.status_var.set("Could not access the clipboard")
        return "break"

    def save_as_file(self):
        doc = self.doc
        file_path = filedialog.asksaveasfilename(
            parent=self.root,
            defaultextension=".cuff",
            filetypes=[("CuffScript Files", "*.cuff"), ("All files", "*")],
        )
        if not file_path:
            return False
        new_path = Path(file_path).resolve()
        other = self._find_document(new_path)
        if other is not None and other is not doc:
            messagebox.showerror(
                "Save Error",
                "This file is already open in another tab.\nClose that tab first.",
                parent=self.root,
            )
            return False
        if new_path.exists() and new_path != doc.path and new_path.is_dir():
            messagebox.showerror(
                "Save Error", "That path is a folder.", parent=self.root
            )
            return False
        try:
            write_file(
                new_path, doc.editor.get("1.0", "end-1c"), doc.line_ending, doc.has_bom
            )
            doc.disk_stamp = disk_stamp(new_path)
        except Exception as exc:
            messagebox.showerror(
                "Save Error", f"Could not save the file.\n{exc}", parent=self.root
            )
            return False
        doc.path = new_path
        doc.editor.edit_modified(False)
        doc.dirty = False
        if self.folder is None:
            self.set_folder(new_path.parent)
        else:
            self.refresh_tree()
        self.select_in_tree(new_path)
        self.update_title()
        self.status_var.set("Saved")
        return True
