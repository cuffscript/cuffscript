"""From an error report in the terminal to the line it is about."""

import tkinter as tk
from pathlib import Path

from .language import tk_column
from .reports import extract_error_line, parse_error_header


class ErrorLinksMixin:
    def _in_error_report(self, line_no):
        """Whether an output line is the engine's text on stderr, where its error reports are."""
        try:
            return "error" in self.output.tag_names(f"{line_no}.0")
        except tk.TclError:
            return False

    def _error_context(self, output_line):
        # A report with a backtrace can be longer than 18 lines: inside one, the search goes up to its first line.
        limit = 18
        if self._in_error_report(output_line):
            limit = 600
        for line_no in range(output_line, max(0, output_line - limit), -1):
            if limit > 18 and line_no < output_line and not self._in_error_report(line_no):
                break
            text = self.output.get(f"{line_no}.0", f"{line_no}.end")
            parsed = parse_error_header(text)
            if parsed:
                return parsed
        return None

    def _error_target_document(self, source_path):
        run_doc = self.last_run_doc if self.last_run_doc in self.docs else None
        if source_path is None or source_path == "current code":
            if run_doc is not None:
                return run_doc, None
            if self.last_run_path is None:
                return None, "The tab used for this run is closed"
            source_path = str(self.last_run_path)
        try:
            candidate = Path(source_path)
            if not candidate.is_absolute():
                candidate = self.last_run_dir / candidate
            candidate = candidate.resolve()
        except (OSError, ValueError):
            return None, "The error came from another file"
        existing = self._find_document(candidate)
        if existing is not None:
            return existing, None
        if candidate.is_file():
            self.load_file(candidate)
            return self._find_document(candidate), None
        return None, "The error came from another file"

    def go_to_error_line(self, event):
        try:
            output_index = self.output.index(f"@{event.x},{event.y}")
            output_line = int(output_index.split(".")[0])
            clicked_text = self.output.get(f"{output_line}.0", f"{output_line}.end")
            clicked = extract_error_line(
                clicked_text, self._in_error_report(output_line)
            )
            context = self._error_context(output_line)
            if clicked and clicked[2] is not None:
                source_line, source_column, source_path = clicked
            elif clicked and clicked[1] is None:
                source_line = clicked[0]
                source_column = context[1] if context else None
                source_path = context[2] if context else None
            elif context:
                source_line, source_column, source_path = context
            else:
                return
            doc, reason = self._error_target_document(source_path)
            if doc is None:
                self.status_var.set(reason or "Could not locate the error")
                return
            if (
                doc is self.last_run_doc
                and doc.editor.get("1.0", "end-1c") != self.last_run_source
            ):
                self.status_var.set(
                    "The source changed after the run; cannot navigate to the error"
                )
                return
            self.select_document(doc)
            last_line = int(self.editor.index("end-1c").split(".")[0])
            if not 1 <= source_line <= last_line:
                return
            self.editor.focus_set()
            code = self.editor.get(f"{source_line}.0", f"{source_line}.end")
            if source_column is None:
                # A backtrace row names no column: the start of the code on the line.
                column_index = len(code) - len(code.lstrip(" \t"))
            else:
                # The engine counts characters; Tk counts one outside the BMP (an emoji) as two.
                column_index = tk_column(
                    code, min(max(0, source_column - 1), len(code))
                )
            self.editor.mark_set(tk.INSERT, f"{source_line}.{column_index}")
            self.editor.see(f"{source_line}.{column_index}")
            self.editor.tag_remove("sel", "1.0", tk.END)
            self.editor.tag_remove("error_line", "1.0", tk.END)
            self.editor.tag_add("error_line", f"{source_line}.0", f"{source_line}.end")
            self.update_status()
        except (tk.TclError, ValueError):
            return

    def on_output_motion(self, event):
        try:
            line_number = int(self.output.index(f"@{event.x},{event.y}").split(".")[0])
            line_text = self.output.get(f"{line_number}.0", f"{line_number}.end")
            clickable = (
                extract_error_line(line_text, self._in_error_report(line_number))
                is not None
                or self._error_context(line_number) is not None
            )
            self.output.config(cursor="hand2" if clickable else "xterm")
        except tk.TclError:
            self.output.config(cursor="xterm")
