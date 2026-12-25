"""The commands of the Edit menu."""

import os
import subprocess
import tkinter as tk
from pathlib import Path
from tkinter import simpledialog


class EditingMixin:
    COMMENT_PREFIX = "note: "

    def undo(self):
        try:
            self.editor.edit_undo()
            self.editor.see(tk.INSERT)
        except tk.TclError:
            pass
        return "break"

    def redo(self):
        try:
            self.editor.edit_redo()
            self.editor.see(tk.INSERT)
        except tk.TclError:
            pass
        return "break"

    def cut(self):
        try:
            text = self.editor.get("sel.first", "sel.last")
            self.root.clipboard_clear()
            self.root.clipboard_append(text)
            self.editor.edit_separator()
            self.editor.delete("sel.first", "sel.last")
            self.editor.edit_separator()
            self.editor.see(tk.INSERT)
        except tk.TclError:
            pass
        self.editor.focus_set()
        return "break"

    def copy(self):
        try:
            text = self.editor.get("sel.first", "sel.last")
            self.root.clipboard_clear()
            self.root.clipboard_append(text)
        except tk.TclError:
            pass
        return "break"

    def paste(self):
        def apply():
            if self.editor.tag_ranges("sel"):
                self.editor.delete("sel.first", "sel.last")
            self.editor.insert(tk.INSERT, text)

        try:
            text = self.root.clipboard_get()
            self._edit_as_one_step(apply)
            self.editor.see(tk.INSERT)
        except tk.TclError:
            pass
        self.editor.focus_set()
        return "break"

    def select_all(self, event=None):
        self.editor.tag_add("sel", "1.0", "end-1c")
        self.editor.mark_set(tk.INSERT, "1.0")
        self.editor.see(tk.INSERT)
        self.editor.focus_set()
        return "break"

    def go_to_line(self, event=None):
        last_line = int(self.editor.index("end-1c").split(".")[0])
        line = simpledialog.askinteger(
            "Go to Line",
            f"Line number (1-{last_line}):",
            minvalue=1,
            maxvalue=last_line,
            parent=self.root,
        )
        if line is not None:
            self.editor.mark_set(tk.INSERT, f"{line}.0")
            self.editor.see(tk.INSERT)
            self.editor.focus_set()
            self.update_status()
        return "break"

    def duplicate_line(self, event=None):
        line = int(self.editor.index(tk.INSERT).split(".")[0])
        content = self.editor.get(f"{line}.0", f"{line}.end")
        self.editor.edit_separator()
        self.editor.insert(f"{line}.end", "\n" + content)
        self.editor.edit_separator()
        self.editor.mark_set(tk.INSERT, f"{line + 1}.end")
        self.editor.see(tk.INSERT)
        self.editor.focus_set()
        return "break"

    def delete_line(self, event=None):
        line = int(self.editor.index(tk.INSERT).split(".")[0])
        last_line = int(self.editor.index("end-1c").split(".")[0])
        self.editor.edit_separator()
        if last_line == 1:
            self.editor.delete("1.0", "end-1c")
        elif line < last_line:
            self.editor.delete(f"{line}.0", f"{line + 1}.0")
        else:
            self.editor.delete(f"{line - 1}.end", f"{line}.end")
            self.editor.mark_set(tk.INSERT, f"{line - 1}.end")
        self.editor.edit_separator()
        self.editor.see(tk.INSERT)
        self.editor.focus_set()
        return "break"

    def _selected_lines(self):
        try:
            start_line = int(self.editor.index("sel.first").split(".")[0])
            end_index = self.editor.index("sel.last")
            end_line = int(end_index.split(".")[0])
            if end_index.endswith(".0") and end_line > start_line:
                end_line -= 1
        except tk.TclError:
            start_line = end_line = int(self.editor.index(tk.INSERT).split(".")[0])
        return start_line, end_line

    def format_document(self, event=None):
        """Lays out the whole file with cufffmt, as one step that Undo takes back. A file that does not parse, or a
        result that fails one of the formatter's checks, is left as it is and the status bar says why."""
        if self.doc is None:
            return "break"
        if self.formatter_path is None or not Path(self.formatter_path).is_file():
            self.formatter_path = self.find_formatter()
        if self.formatter_path is None:
            self.status_var.set("Formatter not found: put cufffmt beside cuffc, or set CUFFFMT_PATH")
            return "break"
        editor = self.editor
        source = editor.get("1.0", "end-1c")
        options = {"stdout": subprocess.PIPE, "stderr": subprocess.PIPE}
        if os.name == "nt":
            options["creationflags"] = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        self.status_var.set("Formatting...")
        self.root.update_idletasks()
        try:
            result = subprocess.run(
                [str(self.formatter_path), "-"],
                input=source.encode("utf-8", "surrogatepass"),
                timeout=60,
                **options,
            )
        except subprocess.TimeoutExpired:
            self.status_var.set("Not formatted: the formatter did not finish")
            return "break"
        except (OSError, subprocess.SubprocessError, ValueError) as exc:
            self.status_var.set(f"Not formatted: {exc}")
            return "break"
        if result.returncode != 0:
            message = result.stderr.decode("utf-8", "replace")
            if "it does not parse" in message:
                self.status_var.set("Not formatted: the file has a syntax error (see Problems)")
            else:
                first = message.strip().splitlines()[0] if message.strip() else "the formatter failed"
                self.status_var.set(first.split(": ", 1)[-1] if first.startswith("<stdin>") else first)
            return "break"
        formatted = result.stdout.decode("utf-8", "replace")
        if formatted == source:
            self.status_var.set("Already formatted")
            return "break"
        line, column = editor.index(tk.INSERT).split(".")
        top = editor.yview()[0]

        def apply():
            editor.delete("1.0", "end-1c")
            editor.insert("1.0", formatted)

        self._edit_as_one_step(apply)
        editor.tag_remove("sel", "1.0", tk.END)
        editor.mark_set(tk.INSERT, f"{line}.{column}")
        editor.yview_moveto(top)
        self.status_var.set("Formatted")
        return "break"

    def toggle_comment(self, event=None):
        start_line, end_line = self._selected_lines()
        lines = [
            self.editor.get(f"{n}.0", f"{n}.end")
            for n in range(start_line, end_line + 1)
        ]
        if (
            len(lines) >= 2
            and lines[0].strip() == "note:"
            and lines[-1].strip() == "endnote"
        ):
            return self.uncomment_selection()
        content = [text for text in lines if text.strip()]
        commented = bool(content) and all(
            text.lstrip(" \t").startswith(self.COMMENT_PREFIX) for text in content
        )
        self.editor.edit_separator()
        for number, text in zip(range(start_line, end_line + 1), lines):
            if not text.strip():
                continue
            indent = len(text) - len(text.lstrip(" \t"))
            if commented:
                self.editor.delete(
                    f"{number}.{indent}",
                    f"{number}.{indent + len(self.COMMENT_PREFIX)}",
                )
            else:
                self.editor.insert(f"{number}.{indent}", self.COMMENT_PREFIX)
        self.editor.edit_separator()
        self.editor.focus_set()
        return "break"

    def uncomment_selection(self):
        try:
            start_line = int(self.editor.index("sel.first").split(".")[0])
            end_index = self.editor.index("sel.last")
            end_line = int(end_index.split(".")[0])
            if end_index.endswith(".0") and end_line > start_line:
                end_line -= 1
        except tk.TclError:
            start_line = end_line = int(self.editor.index(tk.INSERT).split(".")[0])
        start = f"{start_line}.0"
        end = f"{end_line}.end"
        content = self.editor.get(start, end)
        lines = content.splitlines()
        if (
            len(lines) >= 2
            and lines[0].strip() == "note:"
            and lines[-1].strip() == "endnote"
        ):
            replacement = "\n".join(lines[1:-1])
            self.editor.edit_separator()
            self.editor.delete(start, end)
            self.editor.insert(start, replacement)
            self.editor.edit_separator()
        self.editor.focus_set()
        return "break"

    def _edit_as_one_step(self, action):
        editor = self.editor
        editor.configure(autoseparators=False)
        editor.edit_separator()
        try:
            action()
        finally:
            editor.edit_separator()
            editor.configure(autoseparators=True)
