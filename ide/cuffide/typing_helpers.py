"""What typing does beside putting in characters: indentation, pairs of brackets and quotes."""

import re
import sys
import tkinter as tk

from .language import BRACKET_PAIRS, CLOSING_BRACKETS, QUOTES, blank_literals, is_ident_part


class TypingMixin:
    # A bracket or quote typed in code is closed at once only when the cursor is followed by one of these (or by the end of
    # the line), so typing in front of a word inserts just the one character.
    AUTO_CLOSE_BEFORE = frozenset(" \t\n)]},;:")

    def insert_indent(self, event=None):
        try:
            self.editor.index("sel.first")
            return self.indent_selection()
        except tk.TclError:
            self.editor.insert(tk.INSERT, "    ")
            self.editor.see(tk.INSERT)
            return "break"

    def indent_selection(self):
        try:
            start_line = int(self.editor.index("sel.first").split(".")[0])
            end_index = self.editor.index("sel.last")
            end_line = int(end_index.split(".")[0])
            if end_index.endswith(".0") and end_line > start_line:
                end_line -= 1
        except tk.TclError:
            self.editor.insert(tk.INSERT, "    ")
            return "break"
        self.editor.edit_separator()
        for line in range(start_line, end_line + 1):
            self.editor.insert(f"{line}.0", "    ")
        self.editor.edit_separator()
        self.editor.tag_remove("sel", "1.0", tk.END)
        self.editor.tag_add("sel", f"{start_line}.0", f"{end_line}.end")
        return "break"

    def remove_indent(self, event=None):
        try:
            start_line = int(self.editor.index("sel.first").split(".")[0])
            end_index = self.editor.index("sel.last")
            end_line = int(end_index.split(".")[0])
            if end_index.endswith(".0") and end_line > start_line:
                end_line -= 1
        except tk.TclError:
            start_line = end_line = int(self.editor.index(tk.INSERT).split(".")[0])
        self.editor.edit_separator()
        for line in range(start_line, end_line + 1):
            prefix = self.editor.get(f"{line}.0", f"{line}.0+4c")
            if prefix.startswith("\t"):
                self.editor.delete(f"{line}.0", f"{line}.0+1c")
            else:
                spaces = len(prefix) - len(prefix.lstrip(" "))
                remove_count = min(4, spaces)
                if remove_count:
                    self.editor.delete(f"{line}.0", f"{line}.0+{remove_count}c")
        self.editor.edit_separator()
        return "break"

    def insert_newline(self, event=None):
        try:
            if self.editor.tag_ranges("sel"):
                self.editor.delete("sel.first", "sel.last")
            line_start = self.editor.index("insert linestart")
            current_line = self.editor.get(line_start, tk.INSERT)
            full_line = self.editor.get(line_start, f"{line_start} lineend")
            indent = re.match(r"[ \t]*", current_line).group(0)
            # Enter between a pair of brackets, `[|]`: the closing one goes to a line of its own and the cursor to an
            # indented line between them.
            opening = self.editor.get("insert-1c", tk.INSERT)
            if (
                opening in BRACKET_PAIRS
                and self.editor.get(tk.INSERT, "insert+1c") == BRACKET_PAIRS[opening]
                and self._cursor_context()[0] == "code"
            ):
                self.editor.edit_separator()
                self.editor.insert(tk.INSERT, "\n" + indent + "    ")
                self.editor.mark_set("pair_close", tk.INSERT)
                self.editor.mark_gravity("pair_close", tk.LEFT)
                self.editor.insert(tk.INSERT, "\n" + indent)
                self.editor.mark_set(tk.INSERT, "pair_close")
                self.editor.mark_unset("pair_close")
                self.editor.edit_separator()
                self.editor.see(tk.INSERT)
                return "break"
            indent = self._indent_after(current_line, full_line, indent)
            self.editor.insert(tk.INSERT, "\n" + indent)
            self.editor.edit_separator()
            self.editor.see(tk.INSERT)
            return "break"
        except tk.TclError:
            return None

    def _indent_after(self, before, full_line, indent):
        """The indentation of a new line after the text `before` the cursor: one level deeper after `do:` and after a
        bracket opened on this line, and that of the statement's first line once its last bracket is closed."""
        editor = self.editor
        if self._cursor_context()[0] == "string":
            return indent
        tags = editor.tag_names("insert linestart")
        if "comment" in tags or "string" in tags or "pattern" in tags:
            if not before.lstrip().startswith(("note", '"', "'", 'f"', 'p"')):
                return indent  # inside a comment or a text that began on an earlier line
        code = blank_literals(before)
        if re.search(r"\bdo:\s*$", code):
            return indent if re.search(r"\bend\s*$", full_line.strip()) else indent + "    "
        opened = []
        closes = None
        for offset, char in enumerate(code):
            if char in BRACKET_PAIRS:
                opened.append(char)
            elif char in CLOSING_BRACKETS:
                if opened:
                    opened.pop()
                else:
                    closes = offset
        if opened:
            return indent + "    "
        if closes is not None and not self._open_brackets()[1]:
            closing = code[closes]
            opening = next(key for key, value in BRACKET_PAIRS.items() if value == closing)
            match = self._find_matching_bracket(
                editor.index(f"insert linestart+{closes}c"), opening, closing, -1
            )
            if match is not None:
                first = editor.get(f"{match} linestart", f"{match} lineend")
                return re.match(r"[ \t]*", first).group(0)
        return indent

    def smart_backspace(self, event=None):
        if not self.editor.tag_ranges("sel") and self._at_empty_pair():
            self.editor.delete("insert-1c", "insert+1c")
            return "break"
        line_start = self.editor.index("insert linestart")
        before_cursor = self.editor.get(line_start, tk.INSERT)
        if before_cursor and not before_cursor.strip():
            if before_cursor.endswith("\t"):
                self.editor.delete("insert-1c", tk.INSERT)
                return "break"
            trailing_spaces = len(before_cursor) - len(before_cursor.rstrip(" "))
            if trailing_spaces:
                remove_count = (trailing_spaces - 1) % 4 + 1  # to the level before
                self.editor.delete(f"insert-{remove_count}c", tk.INSERT)
                return "break"
        return None

    def _cursor_context(self, index=tk.INSERT):
        """Where `index` is: ("code", None), ("string", the quote that opened it) or ("comment", None).

        Strings and `note:` comments come from the text of the line, so a quote or `note:` typed a moment ago counts before
        the highlighter has run; a `note:` block over several lines comes from the highlighter's tags."""
        editor = self.editor
        comment = editor.tag_prevrange("comment", index)
        if (
            comment
            and editor.compare(comment[0], "<", index)
            and editor.compare(index, "<=", comment[1])
            and editor.compare(comment[0], "<", f"{index} linestart")
        ):
            return ("comment", None)
        before = editor.get(f"{index} linestart", index)
        quote = None
        i = 0
        while i < len(before):
            char = before[i]
            if quote:
                if char == "\\":
                    i += 2
                    continue
                if char == quote:
                    quote = None
            elif char in QUOTES:
                quote = char
            elif (
                before.startswith("note", i)
                and before[i + 4 : i + 5] == ":"
                and not is_ident_part(before[i - 1] if i else "")
            ):
                return ("comment", None)
            i += 1
        return ("string", quote) if quote else ("code", None)

    def _at_empty_pair(self):
        """Whether the cursor is between an opening bracket and its closing one, `(|)`, or inside an empty string, `"|"`."""
        pair = self.editor.get("insert-1c", "insert+1c")
        if len(pair) != 2:
            return False
        if BRACKET_PAIRS.get(pair[0]) == pair[1]:
            return self._cursor_context()[0] == "code"
        if pair[0] in QUOTES and pair[0] == pair[1]:
            return self._cursor_context() == ("string", pair[0])
        return False

    def _wrap_selection(self, opening, closing):
        """Puts the selected text between `opening` and `closing` and keeps it selected; False when nothing is selected."""
        try:
            start = self.editor.index("sel.first")
            end = self.editor.index("sel.last")
        except tk.TclError:
            return False
        text = self.editor.get(start, end)
        self.editor.edit_separator()
        self.editor.delete(start, end)
        self.editor.insert(start, opening + text + closing)
        inner_start = f"{start}+1c"
        inner_end = f"{start}+{1 + len(text)}c"
        self.editor.tag_remove("sel", "1.0", tk.END)
        self.editor.tag_add("sel", inner_start, inner_end)
        self.editor.mark_set(tk.INSERT, inner_end)
        self.editor.edit_separator()
        return True

    def _insert_pair(self, opening, closing):
        self.editor.edit_separator()
        self.editor.insert(tk.INSERT, opening + closing)
        self.editor.mark_set(tk.INSERT, "insert-1c")
        self.editor.edit_separator()
        self.editor.see(tk.INSERT)

    def auto_pair(self, event):
        """Brackets and quotes typed in the editor: an opening one is closed at once with the cursor between the two, a
        closing one typed in front of the same character steps over it, and a selection is put between the pair. Inside a
        string or a comment only the step over a string's own closing quote applies."""
        char = getattr(event, "char", "")
        if not char or len(char) != 1:
            return None
        # Command is Mod1 on macOS. Other platforms are not checked: AltGr, which types brackets on many keyboards, reports
        # Control and Alt on Windows, and Windows reports Num Lock as a modifier.
        if sys.platform == "darwin" and event.state & 0x08:
            return None
        if char in "(,":
            self.root.after_idle(self.update_hint, True)
        if char in BRACKET_PAIRS:
            closing = BRACKET_PAIRS[char]
            if self._wrap_selection(char, closing):
                return "break"
            after = self.editor.get(tk.INSERT, "insert+1c")
            if self._cursor_context()[0] != "code" or (after and after not in self.AUTO_CLOSE_BEFORE):
                return None
            self._insert_pair(char, closing)
            return "break"
        if char in CLOSING_BRACKETS:
            if self.editor.tag_ranges("sel") or self.editor.get(tk.INSERT, "insert+1c") != char:
                return None
            if self._cursor_context()[0] != "code":
                return None
            self.editor.mark_set(tk.INSERT, "insert+1c")
            self.editor.see(tk.INSERT)
            return "break"
        if char in QUOTES:
            if self._wrap_selection(char, char):
                return "break"
            where, quote = self._cursor_context()
            before = self.editor.get("insert-1c", tk.INSERT)
            after = self.editor.get(tk.INSERT, "insert+1c")
            if where == "string":
                line = self.editor.get("insert linestart", tk.INSERT)
                escaped = (len(line) - len(line.rstrip("\\"))) % 2 == 1
                if quote == char and after == char and not escaped:  # the string's own closing quote
                    self.editor.mark_set(tk.INSERT, "insert+1c")
                    self.editor.see(tk.INSERT)
                    return "break"
                return None
            if where == "comment":
                return None
            # f"..." and p"..." keep their prefix; after any other letter, digit or quote (it's, x'') one quote is typed.
            prefix = before in "fp" and char == '"' and before != "" and not is_ident_part(
                self.editor.get("insert-2c", "insert-1c")
            )
            if before and not prefix and (is_ident_part(before) or before in QUOTES):
                return None
            if after and after not in self.AUTO_CLOSE_BEFORE:
                return None
            self._insert_pair(char, char)
            return "break"
        return None
