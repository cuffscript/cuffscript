"""Problems: what cuffc finds wrong with the open files while they are written, and what can be done about it."""

import os
import queue
import subprocess
import sys
import threading
import tkinter as tk

from .fixes import advice_for, fixes_for
from .language import tk_column
from .reports import parse_problems


class ProblemsMixin:
    CHECK_DELAY = 400  # milliseconds after the colours are done
    TIP_DELAY = 350

    def _init_problems(self):
        self.problem_job = None
        self.problem_poll_job = None
        self.problem_pending = 0
        self.problem_queue = queue.Queue()
        self.problem_tip = None
        self.problem_tip_of = None  # (the problem, whether the keyboard asked for it)
        self.problem_tip_job = None

    def _engine_key(self):
        try:
            return (str(self.engine_path), self.engine_path.stat().st_mtime)
        except (OSError, AttributeError):
            return (str(getattr(self, "engine_path", None)), None)

    def schedule_problems(self):
        if getattr(self, "problem_queue", None) is None:
            return
        if self.problem_job is not None:
            try:
                self.root.after_cancel(self.problem_job)
            except tk.TclError:
                pass
        self.problem_job = self.root.after(self.CHECK_DELAY, self.check_problems)

    def recheck_problems(self):
        """The compiler changed: every open document needs a new check."""
        if getattr(self, "problem_queue", None) is None:
            return
        for doc in self.docs:
            doc.checked_key = None
        self.schedule_problems()

    def check_problems(self):
        self.problem_job = None
        doc = self.doc
        if doc is None or doc not in self.docs:
            return
        if self.problem_pending:
            # One engine process at a time: a slow check must not pile up behind typing.
            self.schedule_problems()
            return
        source = doc.editor.get("1.0", "end-1c")
        key = (source, self._engine_key())
        if key == doc.checked_key:
            # The same text as before, but Undo brings a deleted word back without its underline.
            there = sum(doc.editor.get(start, end) == problem["text"] for start, end, problem in self.problem_places())
            if there != sum("text" in problem for problem in doc.problems):
                self._mark_problems(doc)
            return
        usable = bool(
            self.engine_path
            and self.engine_path.is_file()
            and (os.name == "nt" or os.access(self.engine_path, os.X_OK))
        )
        if not usable:
            self.problem_note = (
                "Compiler not found. Select one with Settings > Select Compiler."
            )
            return self._finish_problems(doc, key, [])
        # Before 7.0.0 cuffc had no --check; --ast reads the program and finds what is wrong with its syntax.
        flag = next((f for f in ("--check", "--ast") if f in self._known_flags()), None)
        if flag is None:
            self.problem_note = (
                "This compiler cannot check a program (it has no --check option)."
            )
            return self._finish_problems(doc, key, [])
        if len(source) > self.LARGE_FILE_CHARS:
            self.problem_note = "The check is off for very large files."
            return self._finish_problems(doc, key, [])
        self.problem_note = "No problems detected in the open files."
        doc.check_token += 1
        self.problem_pending += 1
        threading.Thread(
            target=self._problem_worker,
            args=(doc, doc.check_token, key, str(self.engine_path), flag, source),
            daemon=True,
        ).start()
        if self.problem_poll_job is None:
            self.problem_poll_job = self.root.after(60, self._poll_problems)

    def _problem_worker(self, doc, token, key, engine, flag, source):
        options = {"stdout": subprocess.DEVNULL, "stderr": subprocess.PIPE}
        if os.name == "nt":
            options["creationflags"] = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        try:
            result = subprocess.run(
                [engine, flag, "-"],
                input=source.encode("utf-8", "replace"),
                timeout=10,
                **options,
            )
            outcome = (
                "ok",
                result.returncode,
                result.stderr.decode("utf-8", "replace"),
            )
        except subprocess.TimeoutExpired:
            outcome = ("timeout",)
        except (OSError, subprocess.SubprocessError, ValueError) as exc:
            outcome = ("failed", str(exc))
        self.problem_queue.put((doc, token, key, outcome))

    def _poll_problems(self):
        self.problem_poll_job = None
        try:
            while True:
                doc, token, key, outcome = self.problem_queue.get_nowait()
                self.problem_pending = max(0, self.problem_pending - 1)
                if doc not in self.docs or token != doc.check_token:
                    continue
                if outcome[0] == "ok":
                    problems = parse_problems(outcome[2], outcome[1]) or advice_for(key[0])
                else:
                    problems = []
                    self.problem_note = "The check did not finish."
                if doc.editor.get("1.0", "end-1c") != key[0]:
                    self.schedule_problems()
                    continue
                self._finish_problems(doc, key, problems)
        except queue.Empty:
            pass
        if self.problem_pending > 0:
            self.problem_poll_job = self.root.after(60, self._poll_problems)

    def _finish_problems(self, doc, key, problems):
        doc.problems = problems
        doc.checked_key = key
        self._mark_problems(doc)
        self._refresh_problems_ui()

    def _mark_problems(self, doc):
        """Underline each problem in its editor, and mark the number of its line. Each has a tag of its own as well, which
        moves with the text and so says where the problem is after an edit."""
        editor, numbers = doc.editor, doc.line_numbers
        if doc is self.doc:
            self.close_problem_tip()
        old = [tag for tag in editor.tag_names() if tag.startswith("problem_")]
        if old:
            editor.tag_delete(*old)
            for tag in ("problem", "advice"):
                editor.tag_remove(tag, "1.0", tk.END)
        for advice, tag in enumerate(("problem", "advice")):
            numbers.tag_remove(tag, "1.0", tk.END)  # an empty line has its number marked and nothing underlined
            numbers.tag_configure(tag, foreground=self.PROBLEM_COLORS[advice])
        last = int(editor.index("end-1c").split(".")[0])
        for number, problem in enumerate(doc.problems):
            line = min(max(problem["line"], 1), last)
            kind = "advice" if problem.get("advice") else "problem"
            numbers.tag_add(kind, f"{line}.0", f"{line}.end")
            text = editor.get(f"{line}.0", f"{line}.end")
            column = problem["column"] - 1
            length = max(1, problem["length"])
            if column >= len(text):
                column, length = len(text) - 1, 1
            if column < 0:
                continue
            end = min(len(text), column + length)
            problem["text"] = text[column:end]
            for tag in (kind, f"problem_{number}"):
                editor.tag_add(tag, f"{line}.{tk_column(text, column)}", f"{line}.{tk_column(text, end)}")

    def go_to_problem(self, number):
        doc, problem = self.problem_items[number]
        if doc not in self.docs:
            return
        self.select_document(doc)
        editor = self.editor
        place = next((start for start, _end, marked in self.problem_places() if marked is problem), None)
        if place is not None:
            self._show_problem(problem, place)
            return
        last = int(editor.index("end-1c").split(".")[0])
        line = min(max(problem["line"], 1), last)
        text = editor.get(f"{line}.0", f"{line}.end")
        column = min(max(problem["column"] - 1, 0), len(text))
        index = f"{line}.{tk_column(text, column)}"
        editor.tag_remove("sel", "1.0", tk.END)
        editor.mark_set(tk.INSERT, index)
        editor.see(index)
        editor.focus_set()
        self.update_status()

    # ---- a problem in the text ----------------------------------------------------------------------------------

    def problem_places(self):
        """[(start, end, problem)] of the active document, from the top. A problem whose text is gone has no place."""
        editor, found = self.editor, []
        for number, problem in enumerate(self.doc.problems):
            ranges = editor.tag_ranges(f"problem_{number}")
            if ranges:
                found.append((str(ranges[0]), str(ranges[-1]), problem))
        return sorted(found, key=lambda place: tuple(map(int, place[0].split("."))))

    def problem_at(self, index):
        """The problem that is marked at `index`, its end included, or None."""
        editor = self.editor
        for start, end, problem in self.problem_places():
            if editor.compare(start, "<=", index) and editor.compare(index, "<=", end):
                return problem
        return None

    def next_problem(self, step=1):
        places = self.problem_places()
        if not places:
            self.status_var.set("No problems in this file")
            return "break"
        editor = self.editor
        if step > 0:
            wanted = next((place for place in places if editor.compare(place[0], ">", tk.INSERT)), places[0])
        else:
            wanted = next((place for place in reversed(places) if editor.compare(place[0], "<", tk.INSERT)), places[-1])
        self._show_problem(wanted[2], wanted[0])
        self.status_var.set(f"Problem {places.index(wanted) + 1} of {len(places)}")
        return "break"

    def _show_problem(self, problem, place):
        editor = self.editor
        editor.tag_remove("sel", "1.0", tk.END)
        editor.mark_set(tk.INSERT, place)
        editor.see(place)
        editor.focus_set()
        self.update_status()
        self.root.update_idletasks()  # scrolling closes the box, so it comes after
        self.open_problem_tip(problem, by_key=True)

    def on_editor_motion(self, event):
        """The box with a problem's text opens when the pointer rests on its underline."""
        editor = event.widget
        if editor is not self.editor or not self.doc.problems:
            return
        index = editor.index(f"@{event.x},{event.y}")
        box = editor.bbox(index)
        inside = box is not None and box[0] <= event.x <= box[0] + box[2] and box[1] <= event.y <= box[1] + box[3]
        names = editor.tag_names(index) if inside else ()
        numbers = [int(name[8:]) for name in names if name.startswith("problem_")]
        problem = self.doc.problems[numbers[0]] if numbers and numbers[0] < len(self.doc.problems) else None
        if self.problem_tip_job is not None:
            self.root.after_cancel(self.problem_tip_job)
            self.problem_tip_job = None
        if self.problem_tip_of is not None:
            if self.problem_tip_of[0] is problem or (problem is None and self.problem_tip_of[1]):
                return
            self.close_problem_tip()
        if problem is not None:
            self.problem_tip_job = self.root.after(self.TIP_DELAY, self.open_problem_tip, problem)

    def close_problem_tip(self, event=None):
        if self.problem_tip_job is not None:
            self.root.after_cancel(self.problem_tip_job)
            self.problem_tip_job = None
        if self.problem_tip is not None:
            self.problem_tip.destroy()
        self.problem_tip = self.problem_tip_of = None

    def follow_problem_tip(self):
        """A box that the keyboard opened stays while the cursor is on its problem."""
        if self.problem_tip_of is not None and self.problem_at(tk.INSERT) is not self.problem_tip_of[0]:
            self.close_problem_tip()

    def open_problem_tip(self, problem, by_key=False):
        self.problem_tip_job = None
        self.close_problem_tip()
        editor = self.editor
        start = next((start for start, _end, marked in self.problem_places() if marked is problem), None)
        box = editor.bbox(start) if start is not None else None
        if box is None:
            return
        self.close_hint()
        dark = self.theme == "dark"
        background = "#252526" if dark else "#ffffff"
        width, height = editor.winfo_width(), editor.winfo_height()
        frame = tk.Frame(editor.master, background=self.PROBLEM_COLORS[bool(problem.get("advice"))])
        inner = tk.Frame(frame, background=background)
        inner.pack(padx=1, pady=1)
        size = max(8, self.font_size - 1)
        rows = [(problem["message"], "#d4d4d4" if dark else "#24292f"), (problem["hint"], "#a0a0a0" if dark else "#6f6f6f")]
        code = problem["code"]
        if self._problem_fixes(problem):
            code += ("   " if code else "") + f"Quick Fix: {self.QUICK_FIX_KEY}"
        rows.append((code, "#4fc1ff" if dark else "#005fb8"))
        for text, color in rows:
            if text:
                tk.Label(
                    inner, text=text, font=(self.font_family, size), background=background, foreground=color,
                    anchor="w", justify=tk.LEFT, wraplength=max(200, min(620, width - 40)), padx=8,
                ).pack(side=tk.TOP, fill=tk.X, pady=1)
        frame.update_idletasks()
        needed_width, needed_height = inner.winfo_reqwidth() + 2, inner.winfo_reqheight() + 2
        top = box[1] + box[3] + 3
        if top + needed_height > height and box[1] > height - top:
            top = max(2, box[1] - needed_height - 3)
        frame.place(in_=editor, x=max(2, min(box[0], width - needed_width - 2)), y=top, bordermode=tk.OUTSIDE)
        frame.lift()
        self.problem_tip, self.problem_tip_of = frame, (problem, by_key)

    # ---- mending it ----------------------------------------------------------------------------------------------

    QUICK_FIX_KEY = "\u2325Return" if sys.platform == "darwin" else "Ctrl+."

    def _problem_fixes(self, problem):
        """What fixes_for has for a problem that is still there as it was checked."""
        editor = self.editor
        for start, end, marked in self.problem_places():
            if marked is problem and editor.get(start, end) == problem.get("text"):
                return fixes_for(problem, problem["text"], editor.get("1.0", "end-1c"), int(start.split(".")[0]))
        return []

    def quick_fix(self, event=None):
        """A menu of the ways to mend the problem at the cursor, or else the first one on its line that has any."""
        line = self.editor.index(tk.INSERT).split(".")[0]
        at_cursor = self.problem_at(tk.INSERT)
        nearby = [problem for start, _end, problem in self.problem_places() if start.split(".")[0] == line]
        nearby.sort(key=lambda problem: problem is not at_cursor)
        for problem in nearby:
            fixes = self._problem_fixes(problem)
            if fixes:
                break
        else:
            self.status_var.set("No quick fix for this problem" if nearby else "No problem on this line")
            return "break"
        self.close_problem_tip()
        menu = self.fix_menu = tk.Menu(self.root, tearoff=False)
        for fix in fixes:
            menu.add_command(label=fix["label"], command=lambda f=fix, p=problem: self.apply_fix(p, f))
        box = self.editor.bbox(tk.INSERT) or (0, 0, 0, 0)
        try:
            menu.tk_popup(self.editor.winfo_rootx() + box[0], self.editor.winfo_rooty() + box[1] + box[3])
        finally:
            menu.grab_release()
        return "break"

    def apply_fix(self, problem, fix):
        place = next((place for place in self.problem_places() if place[2] is problem), None)
        if place is None:
            return
        editor = self.editor

        def change():
            if fix["replace"] is not None:
                editor.delete(place[0], place[1])
                editor.insert(place[0], fix["replace"])
            if fix["insert"] is not None:
                line, text = fix["insert"]
                editor.insert(f"{line}.0", text + "\n")
            self._add_library(fix["library"])

        self._edit_as_one_step(change)
        editor.see(tk.INSERT)
        editor.focus_set()
        self.status_var.set(fix["label"])
