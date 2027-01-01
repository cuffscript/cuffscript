"""The parameters of the call around the cursor."""

import re
import tkinter as tk
from tkinter import font as tkfont

from .functions import FUNCTIONS
from .files import resolve_path
from .language import BRACKET_PAIRS, CLOSING_BRACKETS, KEYWORDS, METHODS, TYPE_NAMES, blank_literals
from .program import (
    MODULE, class_family, describe, find_constructor, loaded_libraries, parameter_spans, read_declarations,
)


class HintMixin:
    MAX_MODULES = 30
    CALL_LINES = 100
    # Words that only begin a statement. A bracket left open above one belongs to a line that is not finished.
    STATEMENT_START = re.compile(
        r"[ \t]*(?:if|else|loop|with|func|class|async|pure|private|return|fail|stop|skip|use|global|constant|add|remove|end)\b"
    )
    CALLED = re.compile(r"(?:(?P<before>[\w)\]}\"']?)[ \t]*(?P<dot>\.)[ \t]*)?(?P<name>[A-Za-z_]\w*)[ \t]*$")
    MAX_HINTS = 4

    def _init_hints(self):
        self.hint = None
        self.hint_shown = None
        self.declared_cache = None

    def _declared(self):
        """What the text of the active tab and the modules it uses declare."""
        source = self.editor.get("1.0", "end-1c")
        folder = self.doc.path.parent if self.doc.path is not None else self._terminal_cwd()
        cached = self.declared_cache
        if cached is not None and cached[0] == source and cached[1] == folder:
            return cached[2]
        functions, classes = {}, {}
        waiting, seen = [source], set()
        while waiting:
            text = waiting.pop(0)
            found = read_declarations(text)
            for known, more in ((functions, found[0]), (classes, found[1])):
                for name, entry in more.items():
                    known.setdefault(name, entry)
            for module in MODULE.finditer(text):
                path = folder / next(part for part in module.groups()[1:] if part) / f"{module.group(1)}.cuff"
                if path in seen or len(seen) >= self.MAX_MODULES:
                    continue
                seen.add(path)
                opened = self._find_document(resolve_path(path))
                try:
                    if opened is not None:
                        waiting.append(opened.editor.get("1.0", "end-1c"))
                    elif path.is_file() and path.stat().st_size <= self.LARGE_FILE_CHARS:
                        waiting.append(path.read_text(encoding="utf-8-sig", errors="replace"))
                except (OSError, ValueError):
                    continue
        self.declared_cache = (source, folder, (functions, classes))
        return functions, classes

    def _open_brackets(self):
        """(where the text looked at starts, [[bracket, offset, commas after it]]) for the brackets open at the cursor,
        outermost first, and the text with its literals blanked out."""
        editor = self.editor
        line = int(editor.index(tk.INSERT).split(".")[0])
        start = f"{max(1, line - self.CALL_LINES)}.0"
        for tag in ("string", "pattern", "comment"):
            span = editor.tag_prevrange(tag, start)
            if span and editor.compare(span[1], ">", start):
                start = str(span[1])  # a literal that began above
        if editor.compare(start, ">", tk.INSERT):
            return start, [], ""
        masked = blank_literals(editor.get(start, tk.INSERT))
        stack = []
        for offset, char in enumerate(masked):
            if char == "\n":
                if stack and self.STATEMENT_START.match(masked, offset + 1):
                    stack.clear()
            elif char in BRACKET_PAIRS:
                stack.append([char, offset, 0])
            elif char in CLOSING_BRACKETS:
                if stack:
                    stack.pop()
            elif char == "," and stack:
                stack[-1][2] += 1
        return start, stack, masked

    def _call_at_cursor(self):
        """The innermost call around the cursor as (name, receiver, argument, index of the name), or None. The receiver
        is None for a plain call, and "" when it is more than a name."""
        if self._cursor_context()[0] == "comment":
            return None
        start, stack, masked = self._open_brackets()
        for bracket, offset, commas in reversed(stack):
            if bracket != "(":
                continue
            line = masked.rfind("\n", 0, offset) + 1
            before = masked[line:offset]
            match = self.CALLED.search(before)
            if match is None or re.search(r"\bfunc[ \t]+(?:[A-Za-z_]\w*[ \t]+)?$", before[: match.start("name")]):
                continue
            name = match.group("name")
            receiver = None
            if match.group("dot"):
                owner = re.search(r"(?<![\w.)\]}])([A-Za-z_]\w*)[ \t]*\.[ \t]*$", before[: match.start("name")])
                receiver = owner.group(1) if owner else ""
            elif name in KEYWORDS:
                continue
            return name, receiver, commas, self.editor.index(f"{start}+{line + match.start('name')}c")
        return None

    def _receiver_classes(self, receiver, classes):
        """The types `receiver` is declared with anywhere in the text; empty when nothing says."""
        if receiver in ("self", "super"):
            above = self.editor.get("1.0", tk.INSERT)
            found = re.findall(r"^class[ \t]+([A-Za-z_]\w*)", above, re.MULTILINE)
            name = found[-1] if found else None
            if receiver == "super" and name in classes:
                name = classes[name][0]
            return {name} if name in classes else set()
        if not receiver:
            return set()
        source = self.editor.get("1.0", "end-1c")
        declared = re.findall(
            r"(?<![\w.])([A-Za-z_]\w*)[ \t]+" + re.escape(receiver) + r"(?![\w])[ \t]*(?:=(?!=)|,|\)|\]|\n|in\b|do\b)", source
        )
        return {name for name in declared if name in classes or name in TYPE_NAMES}

    def _signatures(self, name, receiver):
        """[(name to show, parameters, whether [ ] marks optional ones, description)] that a call may mean."""
        functions, classes = self._declared()
        if receiver is None:
            if name in functions:
                parameters, text = describe(functions[name])
                return [(name, parameters, False, text)]
            if name in classes:
                parameters, text = describe(find_constructor(name, classes))
                return [(name, parameters, False, text)]
            if name not in FUNCTIONS:
                return []
            library, parameters, _methods, text = FUNCTIONS[name]
            if library and library not in loaded_libraries(self.editor.get("1.0", "end-1c")):
                text += f"\nNeeds: use DLC:{library}"
            return [(name, parameters, True, text)]
        types = self._receiver_classes(receiver, classes)
        known = bool(types) and not types & {"any", "object", "empty"}
        found = []
        owners = [owner for owner in classes if not known or owner in types]
        for owner in owners:
            for relative in class_family(owner, classes) if known else [owner]:
                if name in classes[relative][1]:
                    parameters, text = describe(classes[relative][1][name])
                    entry = (f"{relative}.{name}", parameters, False, text)
                    if entry not in found:
                        found.append(entry)
                    break
        if not known or types & TYPE_NAMES:
            for function in METHODS.get(name, ()):
                library, parameters, _methods, text = FUNCTIONS[function]
                parameters = re.sub(r"^\([^,\[)]*(?:,\s*)?", "(", parameters).replace("([, ", "([")
                found.append((name, parameters, True, text))
        return found[: self.MAX_HINTS]

    def show_parameters(self):
        """Edit > Show Parameters: the hint for the call around the cursor, which typing `(` or `,` opens by itself."""
        self.editor.see(tk.INSERT)
        self.update_hint(True)
        if self.hint is None:
            self.status_var.set("No parameters to show: the cursor is in no call of a function that is known")

    def escape(self):
        if self.problem_tip is not None:
            self.close_problem_tip()
        elif self.hint is not None:
            self.close_hint()
        else:
            self.close_find_bar()

    def close_hint(self):
        if self.hint is not None:
            try:
                self.hint.destroy()
            except tk.TclError:
                pass
        self.hint = self.hint_shown = None

    def update_hint(self, opening=False):
        """Shows, moves or closes the hint. Without `opening`, one that is not shown stays so."""
        if self.doc is None or (self.hint is None and not opening):
            return
        try:
            call = self._call_at_cursor()
            caret = self.editor.bbox(tk.INSERT)
            if call is None or caret is None:
                self.close_hint()
                return
            name, receiver, argument, index = call
            # The declarations are read again only for another call, not for every key inside this one.
            if self.hint_shown is not None and self.hint_shown[0] == (name, receiver, index):
                signatures = self.hint_shown[1]
            else:
                signatures = self._signatures(name, receiver)
            if not signatures:
                self.close_hint()
                return
            place = (argument, self.editor.bbox(index), caret[1], caret[0] if self.editor.bbox(index) is None else None)
            shown = ((name, receiver, index), signatures, place)
            if shown == self.hint_shown:
                return
            self.close_hint()
            self.close_problem_tip()
            self._draw_hint(signatures, argument, index, caret)
            self.hint_shown = shown
            self.root.after_idle(self.update_hint)  # the text may have scrolled while the hint was measured
        except tk.TclError:
            self.close_hint()

    def _draw_hint(self, signatures, argument, index, caret):
        editor = self.editor
        dark = self.theme == "dark"
        background = "#252526" if dark else "#ffffff"
        frame = tk.Frame(editor.master, background="#454545" if dark else "#c8c8c8")
        size = max(8, self.font_size - 1)
        font = (self.font_family, size)
        text = tk.Text(
            frame, wrap=tk.WORD, font=font, borderwidth=0, highlightthickness=0, padx=8, pady=4, takefocus=False,
            cursor="arrow", background=background, foreground="#d4d4d4" if dark else "#24292f", height=1, width=1,
        )
        text.tag_configure(
            "current", font=(self.font_family, size, "bold"), foreground="#4fc1ff" if dark else "#005fb8"
        )
        text.tag_configure("description", foreground="#a0a0a0" if dark else "#6f6f6f")
        longest = 0
        for number, (name, parameters, optional, description) in enumerate(signatures):
            if number:
                text.insert(tk.END, "\n")
            text.insert(tk.END, name)
            spans = parameter_spans(parameters, optional)
            current = None
            if argument < len(spans):
                current = spans[argument]
            elif spans and parameters[slice(*spans[-1])] == "...":
                current = spans[-1]
            if current is None:
                text.insert(tk.END, parameters)
            else:
                text.insert(tk.END, parameters[: current[0]])
                text.insert(tk.END, parameters[slice(*current)], "current")
                text.insert(tk.END, parameters[current[1] :])
            longest = max(longest, len(name + parameters))
            if description:
                text.insert(tk.END, "\n" + description, "description")
                longest = max(longest, *(len(line) for line in description.split("\n")))
        width, height = editor.winfo_width(), editor.winfo_height()
        columns = max(20, min(longest + 1, 84, (width - 40) // max(1, tkfont.Font(root=self.root, font=font).measure("0"))))
        text.configure(width=columns)
        text.pack(padx=1, pady=1)
        frame.place(in_=editor, x=0, y=height + 10)  # out of sight, to have its lines counted
        frame.update_idletasks()
        rows = int(self.root.tk.call(text, "count", "-displaylines", "1.0", "end-1c")) + 1
        text.configure(height=rows, state=tk.DISABLED)
        needed_width, needed_height = text.winfo_reqwidth() + 2, text.winfo_reqheight() + 2  # with the frame's border
        called = editor.bbox(index)
        left = called[0] if called is not None and called[1] == caret[1] else caret[0]
        left = max(2, min(left, width - needed_width - 2))
        top = caret[1] + caret[3] + 3
        if top + needed_height > height and caret[1] > height - top:
            top = max(2, caret[1] - needed_height - 3)
        frame.place(in_=editor, x=left, y=top, bordermode=tk.OUTSIDE)
        frame.lift()
        text.bind("<Button-1>", lambda event: (self.close_hint(), "break")[1])
        self.hint = frame
