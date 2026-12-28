"""The editor: its widgets, line numbers, scrolling and colours."""

import sys
import tkinter as tk
from tkinter import ttk

from .language import BRACKET_PAIRS, line_index, scan_highlights, tag_indexes


class EditorMixin:
    BRACKET_SCAN_LIMIT = 20000
    WHEEL_LINES = 1.5  # what a step of the wheel scrolls on Windows

    def _init_editor(self):
        self.highlight_job = None

    def _build_editor_area(self):
        self.paned = tk.PanedWindow(
            self.main_split,
            orient=tk.VERTICAL,
            sashwidth=6,
            sashrelief=tk.RAISED,
            background="#d8d8d8",
            borderwidth=0,
        )
        self.main_split.add(self.paned, minsize=300, stretch="always")

        editor_pane = tk.Frame(self.paned, background="#ffffff")
        tab_bar = tk.Frame(editor_pane, background=self.TAB_BAR_BG)
        tab_bar.pack(side=tk.TOP, fill=tk.X)
        self.tab_list_button = tk.Label(
            tab_bar,
            text="▾",
            background=self.TAB_BAR_BG,
            foreground="#6f6f6f",
            padx=10,
            pady=6,
            cursor="hand2",
        )
        self.tab_list_button.pack(side=tk.RIGHT)
        self.tab_list_button.bind("<Button-1>", self.show_tab_menu)
        self.tab_area = tk.Frame(tab_bar, background=self.TAB_BAR_BG)
        self.tab_area.pack(side=tk.LEFT, fill=tk.X, expand=True)
        self.tab_canvas = tk.Canvas(
            self.tab_area,
            height=34,
            background=self.TAB_BAR_BG,
            borderwidth=0,
            highlightthickness=0,
        )
        self.tab_canvas.pack(side=tk.TOP, fill=tk.X, expand=True)
        self.tab_scrollbar = ttk.Scrollbar(
            self.tab_area,
            orient=tk.HORIZONTAL,
            command=self.tab_canvas.xview,
            style="IDE.Horizontal.TScrollbar",
        )
        self.tab_canvas.configure(xscrollcommand=self.tab_scrollbar.set)
        self.tab_strip = tk.Frame(self.tab_canvas, background=self.TAB_BAR_BG)
        self.tab_window = self.tab_canvas.create_window(
            0, 0, anchor="nw", window=self.tab_strip
        )
        self.tab_strip.bind("<Configure>", self.update_tab_scroll_region)
        self.tab_canvas.bind("<Configure>", self.update_tab_scroll_region)
        self.tab_canvas.bind("<Map>", self.update_tab_scroll_region)
        self.tab_canvas.bind("<Shift-MouseWheel>", self.scroll_tabs)
        self.tab_canvas.bind("<Button-4>", self.scroll_tabs)
        self.tab_canvas.bind("<Button-5>", self.scroll_tabs)
        tk.Frame(editor_pane, height=1, background="#d8d8d8").pack(
            side=tk.TOP, fill=tk.X
        )
        self.doc_container = tk.Frame(editor_pane, background="#ffffff")
        self.doc_container.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        self.paned.add(editor_pane, minsize=180, stretch="always")
        self._build_find_bar(editor_pane)
        self.select_document(self._create_document())

    def _bind_editor(self, doc):
        editor = doc.editor
        editor.bind("<<Modified>>", lambda event, d=doc: self.on_modified(d))
        editor.bind("<KeyRelease>", self.on_key_release)
        editor.bind("<ButtonRelease-1>", self.on_key_release)
        for widget in (editor, doc.line_numbers):
            widget.bind(
                "<MouseWheel>", lambda event, d=doc: self.on_mouse_wheel(event, d)
            )
            widget.bind(
                "<Button-4>", lambda event, d=doc: self.on_linux_wheel(event, d)
            )
            widget.bind(
                "<Button-5>", lambda event, d=doc: self.on_linux_wheel(event, d)
            )

        # Click or drag in the line-number gutter to select whole lines.
        gutter = doc.line_numbers
        for sequence in ("<Button-1>", "<Double-Button-1>", "<Triple-Button-1>"):
            gutter.bind(sequence, lambda event, d=doc: self.gutter_press(event, d))
        gutter.bind("<B1-Motion>", lambda event, d=doc: self.gutter_drag(event, d))
        gutter.bind(
            "<ButtonRelease-1>", lambda event, d=doc: self.gutter_release(event, d)
        )

        modifier = "Command" if sys.platform == "darwin" else "Control"

        editor_shortcuts = {
            f"<{modifier}-n>": self.new_file,
            f"<{modifier}-o>": self.open_file,
            f"<{modifier}-s>": self.save_file,
            f"<{modifier}-Shift-S>": self.save_as_file,
            f"<{modifier}-w>": self.close_current_document,
            f"<{modifier}-x>": self.cut,
            f"<{modifier}-c>": self.copy,
            f"<{modifier}-v>": self.paste,
            f"<{modifier}-f>": self.find_text,
            f"<{modifier}-h>": self.replace_text,
            f"<{modifier}-g>": self.go_to_line,
            f"<{modifier}-a>": self.select_all,
            f"<{modifier}-d>": self.duplicate_line,
            f"<{modifier}-Shift-K>": self.delete_line,
            f"<{modifier}-Shift-C>": self.toggle_comment,
            (
                "<Option-Shift-F>" if sys.platform == "darwin" else "<Alt-Shift-F>"
            ): self.format_document,
            (
                "<Option-space>" if sys.platform == "darwin" else f"<{modifier}-space>"
            ): self.autocomplete,
            (
                "<Option-slash>" if sys.platform == "darwin" else "<Alt-slash>"
            ): self.autocomplete,
            f"<{modifier}-Shift-space>": self.show_parameters,
            f"<{modifier}-b>": self.toggle_sidebar,
            f"<{modifier}-Shift-O>": self.open_folder,
            f"<{modifier}-Shift-F>": self.search_in_files,
            f"<{modifier}-Shift-E>": self.show_explorer,
            f"<{modifier}-Shift-L>": self.show_outline,
            f"<{modifier}-Shift-M>": self.show_problems,
            "<F3>": self.find_next,
            "<Shift-F3>": self.find_previous,
            "<Escape>": self.escape,
            f"<{modifier}-z>": self.undo,
            (
                f"<{modifier}-Shift-z>"
                if sys.platform == "darwin"
                else f"<{modifier}-y>"
            ): self.redo,
        }
        for sequence, callback in editor_shortcuts.items():
            self._bind_shortcut(editor, sequence, callback)
        for sequence, step in self._tab_cycle_sequences():
            try:
                editor.bind(sequence, lambda event, s=step: self.cycle_document(s))
            except tk.TclError:
                pass
        editor.bind("<Tab>", self.insert_indent)
        editor.bind("<Shift-Tab>", self.remove_indent)
        editor.bind("<Return>", self.insert_newline)
        editor.bind("<BackSpace>", self.smart_backspace)
        editor.bind("<KeyPress>", self.auto_pair)
        editor.bind("<FocusOut>", lambda event: (self.close_hint(), self.close_problem_tip()))
        editor.bind("<Motion>", self.on_editor_motion)
        editor.bind("<Leave>", self.close_problem_tip)
        editor.bind("<Button-1>", self.close_problem_tip)

    @staticmethod
    def _gutter_line(doc, event):
        last = int(doc.editor.index("end-1c").split(".")[0])
        try:
            line = int(doc.line_numbers.index(f"@0,{event.y}").split(".")[0])
        except (tk.TclError, ValueError):
            line = last
        return max(1, min(line, last)), last

    @staticmethod
    def _select_lines(doc, anchor, line, last):
        editor = doc.editor
        first, final = min(anchor, line), max(anchor, line)
        start = f"{first}.0"
        end = "end-1c" if final >= last else f"{final + 1}.0"
        editor.tag_remove("sel", "1.0", tk.END)
        editor.tag_add("sel", start, end)
        editor.mark_set(tk.INSERT, end if final >= last or line >= anchor else start)

    def gutter_press(self, event, doc):
        line, last = self._gutter_line(doc, event)
        if event.state & 0x1 and doc.gutter_anchor is not None:
            anchor = doc.gutter_anchor  # Shift+click extends from the previous click
        else:
            anchor = doc.gutter_anchor = line
        doc.editor.focus_set()
        self._select_lines(doc, anchor, line, last)
        return "break"

    def gutter_drag(self, event, doc):
        if doc.gutter_anchor is None:
            return "break"
        height = doc.line_numbers.winfo_height()
        if event.y < 0:
            doc.editor.yview_scroll(-1, "units")
        elif event.y > height:
            doc.editor.yview_scroll(1, "units")
        doc.line_numbers.yview_moveto(doc.editor.yview()[0])
        line, last = self._gutter_line(doc, event)
        if event.y < 0:
            line = int(doc.editor.index("@0,0").split(".")[0])
        elif event.y > height:
            line = int(doc.editor.index(f"@0,{height}").split(".")[0])
        self._select_lines(doc, doc.gutter_anchor, max(1, min(line, last)), last)
        return "break"

    def gutter_release(self, event, doc):
        self.on_key_release(event)
        return "break"

    def sync_scroll(self, doc, *args):
        doc.editor.yview(*args)
        doc.line_numbers.yview(*args)

    def on_editor_scroll(self, doc, first, last):
        doc.vertical_scrollbar.set(first, last)
        doc.line_numbers.yview_moveto(first)
        if doc is self.doc and getattr(doc, "highlight_window", None) is not None:
            self.schedule_highlight()
        if self.hint is not None:
            self.root.after_idle(self.update_hint)
        self.close_problem_tip()

    @staticmethod
    def _wheel_units(event):
        if not event.delta:
            return 0
        if sys.platform == "darwin":
            return -1 if event.delta > 0 else 1
        steps = int(event.delta / 120)
        if steps == 0:
            steps = 1 if event.delta > 0 else -1
        return -steps

    def on_mouse_wheel(self, event, doc):
        units = self._wheel_units(event)
        if event.state & 0x1:
            doc.editor.xview_scroll(units, "units")
        else:
            if sys.platform == "win32":
                doc.editor.yview_scroll(round(units * self.WHEEL_LINES * self._line_height()), "pixels")
            else:
                doc.editor.yview_scroll(units, "units")
            doc.line_numbers.yview_moveto(doc.editor.yview()[0])
        return "break"

    def on_linux_wheel(self, event, doc):
        units = -3 if event.num == 4 else 3
        if event.state & 0x1:
            doc.editor.xview_scroll(units, "units")
        else:
            doc.editor.yview_scroll(units, "units")
            doc.line_numbers.yview_moveto(doc.editor.yview()[0])
        return "break"

    def show_editor_menu(self, event):
        editor = event.widget
        editor.focus_set()
        index = editor.index(f"@{event.x},{event.y}")
        selected = bool(editor.tag_ranges("sel"))
        # A right click inside the selection keeps it; anywhere else moves the caret there.
        if selected and not (
            editor.compare(index, ">=", "sel.first")
            and editor.compare(index, "<", "sel.last")
        ):
            editor.tag_remove("sel", "1.0", tk.END)
            editor.mark_set(tk.INSERT, index)
            selected = False
        elif not selected:
            editor.mark_set(tk.INSERT, index)
        menu = getattr(self, "editor_menu", None)
        if menu is None:
            menu = self.editor_menu = tk.Menu(self.root, tearoff=False)
            menu.add_command(label="Undo", command=self.undo)
            menu.add_command(label="Redo", command=self.redo)
            menu.add_separator()
            menu.add_command(label="Cut", command=self.cut)
            menu.add_command(label="Copy", command=self.copy)
            menu.add_command(label="Paste", command=self.paste)
            menu.add_separator()
            self.insert_menu = self._build_insert_menu(menu)
            menu.add_cascade(label="Insert", menu=self.insert_menu)
            menu.add_separator()
            menu.add_command(label="Select All", command=self.select_all)
            menu.add_command(label="Find...", command=self.find_text)
            menu.add_command(label="Quick Fix...", command=self.quick_fix)
        state = tk.NORMAL if selected else tk.DISABLED
        menu.entryconfigure("Cut", state=state)
        menu.entryconfigure("Copy", state=state)
        menu.entryconfigure("Quick Fix...", state=tk.NORMAL if self.problem_at(tk.INSERT) else tk.DISABLED)
        self._fill_file_menu()
        try:
            menu.tk_popup(event.x_root, event.y_root)
        finally:
            menu.grab_release()
        return "break"

    def on_modified(self, doc):
        if doc not in self.docs:
            return
        if doc.editor.edit_modified():
            doc.editor.edit_modified(False)
            doc.dirty = True
            if doc is not self.doc:
                self._refresh_tab(doc)
            else:
                self.close_problem_tip()
                self.update_line_numbers()
                self.update_title()
                doc.editor.tag_remove("error_line", "1.0", tk.END)
                self.schedule_highlight()
                self.update_status()
                if self.find_visible:
                    self.schedule_find_refresh()
                if self.hint is not None:
                    self.root.after_idle(self.update_hint)

    def on_key_release(self, event=None):
        self.update_status()
        self.sync_outline_cursor()
        self.highlight_matching_bracket()
        self.update_hint()
        self.follow_problem_tip()

    def highlight_matching_bracket(self):
        self.editor.tag_remove("bracket_match", "1.0", tk.END)
        try:
            cursor = self.editor.index(tk.INSERT)
            reverse = {value: key for key, value in BRACKET_PAIRS.items()}
            for position in (f"{cursor}-1c", cursor):
                char = self.editor.get(position, f"{position}+1c")
                if char in BRACKET_PAIRS:
                    opening, closing, direction = char, BRACKET_PAIRS[char], 1
                elif char in reverse:
                    opening, closing, direction = reverse[char], char, -1
                else:
                    continue
                match = self._find_matching_bracket(
                    position, opening, closing, direction
                )
                if match is not None:
                    self.editor.tag_add("bracket_match", position, f"{position}+1c")
                    self.editor.tag_add("bracket_match", match, f"{match}+1c")
                return
        except tk.TclError:
            return

    def _find_matching_bracket(self, position, opening, closing, direction):
        if direction > 0:
            start = self.editor.index(f"{position}+1c")
            text = self.editor.get(start, f"{start}+{self.BRACKET_SCAN_LIMIT}c")
            offsets = range(len(text))
            same = opening
        else:
            start = self.editor.index(f"{position}-{self.BRACKET_SCAN_LIMIT}c")
            text = self.editor.get(start, position)
            offsets = range(len(text) - 1, -1, -1)
            same = closing
        depth = 0
        for offset in offsets:
            char = text[offset]
            if char != opening and char != closing:
                continue
            at = f"{start}+{offset}c"
            tags = self.editor.tag_names(at)
            if "string" in tags or "pattern" in tags or "comment" in tags:
                continue
            if char == same:
                depth += 1
            elif depth == 0:
                return at
            else:
                depth -= 1
        return None

    def update_line_numbers(self):
        if not hasattr(self, "editor"):
            return
        line_count = int(self.editor.index("end-1c").split(".")[0])
        if line_count != self.numbered_lines:
            known, self.numbered_lines = self.numbered_lines, line_count
            digits = max(4, len(str(line_count)) + 1)
            self.line_numbers.config(state=tk.NORMAL, width=digits)
            if line_count < known:
                self.line_numbers.delete(f"{line_count}.end", tk.END)
            else:
                added = "\n".join(str(i) for i in range(known + 1, line_count + 1))
                self.line_numbers.insert(tk.END, "\n" + added if known else added)
            self.line_numbers.config(state=tk.DISABLED)
        self.line_numbers.yview_moveto(self.editor.yview()[0])

    def schedule_highlight(self):
        if self.highlight_job is not None:
            try:
                self.root.after_cancel(self.highlight_job)
            except tk.TclError:
                pass
        self.highlight_job = self.root.after(140, self.highlight_syntax)

    def highlight_syntax(self):
        self.highlight_job = None
        if not self.root.winfo_exists():
            return
        source = self.editor.get("1.0", "end-1c")
        tags = (
            "keyword",
            "builtin",
            "type",
            "string",
            "pattern",
            "comment",
            "number",
            "function",
            "operator",
        )
        if len(source) > self.LARGE_FILE_CHARS:
            self._highlight_visible(source, tags)
            return
        self.doc.highlight_window = None
        spans = scan_highlights(source)
        # "1.0+Ncharsc" is counted from the top on every call, so indexes are given as line.column.
        wanted = tag_indexes(source, spans)
        for tag in tags:
            self._set_tag_ranges(tag, wanted.get(tag, []))
        self.update_outline(source, spans)
        self.schedule_problems()

    def _set_tag_ranges(self, tag, wanted):
        """Gives the tag these ranges. Only what differs from those it has is touched: the text moves its tags along when it
        is edited, and what is tagged again is drawn again."""
        editor = self.editor
        present = self.root.tk.eval(f"{editor} tag ranges {tag}").split()
        if present == wanted:
            return
        old, new = set(zip(present[::2], present[1::2])), set(zip(wanted[::2], wanted[1::2]))
        stale = old - new
        if len(stale) > 500:
            editor.tag_remove(tag, "1.0", tk.END)
            old = set()
        else:
            for first, last in stale:
                editor.tag_remove(tag, first, last)
        missing = [index for pair in new - old for index in pair]
        for first in range(0, len(missing), 2000):
            editor.tag_add(tag, *missing[first : first + 2000])

    def _highlight_visible(self, source, tags):
        """Very large files: colour only the lines around the viewport (re-done on scroll), so
        typing does not wait for a pass over megabytes of text."""
        doc, editor = self.doc, self.editor
        last_line = int(editor.index("end-1c").split(".")[0])
        top = int(editor.index("@0,0").split(".")[0])
        bottom = int(editor.index(f"@0,{editor.winfo_height()}").split(".")[0])
        window = getattr(doc, "highlight_window", None)
        if window is None:
            self.status_var.set(
                "Large file: syntax colouring covers the visible part only; Outline is off"
            )
        elif (window[0] <= top - 100 or window[0] == 1) and (
            window[1] >= bottom + 100 or window[1] >= last_line
        ):
            self.update_outline(None, None)
            return
        start, end = max(1, top - 300), min(last_line, bottom + 300)
        cleared_from = min(start, window[0]) if window else start
        cleared_to = max(end, window[1]) if window else end
        for tag in tags:
            editor.tag_remove(tag, f"{cleared_from}.0", f"{cleared_to}.end")
        chunk = editor.get(f"{start}.0", f"{end}.end")
        index = line_index(chunk)
        by_tag = {}
        for first, last, tag in scan_highlights(chunk):
            pair = []
            for offset in (first, last):
                line, column = index(offset).split(".")
                pair.append(f"{int(line) + start - 1}.{column}")
            by_tag.setdefault(tag, []).extend(pair)
        for tag, pairs in by_tag.items():
            for first in range(0, len(pairs), 2000):
                editor.tag_add(tag, *pairs[first : first + 2000])
        editor.tag_raise("comment")
        doc.highlight_window = (start, end)
        self.update_outline(None, None)
        self.schedule_problems()
