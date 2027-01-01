"""The Problems panel: the list of what is wrong with the open files."""

import sys
import tkinter as tk
from tkinter import ttk


class ProblemListMixin:
    PROBLEM_COLORS = {False: "#f14c4c", True: "#cca700"}  # of a mistake, and of an advice (fixes.advice_for)

    def _init_problem_list(self):
        self.bottom_panel = "terminal"
        self.problem_rows = None
        self.problem_items = []  # (doc, problem) of each row
        self.problem_current = None  # the number of the row that the keys act on
        self.problem_note = "No problems detected in the open files."

    def _build_problems_body(self, output_frame):
        self.problems_body = tk.Frame(output_frame, background="#1e1e1e")
        self.problem_holder = tk.Frame(self.problems_body, background="#1e1e1e")
        rows = self.problem_list = tk.Text(
            self.problem_holder, wrap=tk.WORD, state=tk.DISABLED, font="TkDefaultFont", cursor="arrow",
            background="#1e1e1e", foreground="#cccccc", borderwidth=0, highlightthickness=0, padx=10, pady=4,
        )
        scrollbar = ttk.Scrollbar(
            self.problem_holder, orient=tk.VERTICAL, command=rows.yview, style="IDE.Vertical.TScrollbar"
        )
        rows.configure(yscrollcommand=scrollbar.set)
        scrollbar.pack(side=tk.RIGHT, fill=tk.Y)
        rows.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        rows.tag_configure("row", lmargin2=22, spacing1=4, spacing3=3)
        rows.tag_configure("place", foreground="#8c8c8c")
        rows.tag_configure("hint", foreground="#a0a0a0", lmargin1=22, spacing1=0)
        rows.tag_configure("current", background="#37373d")
        rows.tag_raise("sel")
        self.problem_empty = tk.Label(
            self.problems_body,
            text=self.problem_note,
            background="#1e1e1e",
            foreground="#858585",
            anchor="w",
            justify=tk.LEFT,
            padx=12,
            pady=10,
        )
        self.problem_empty.pack(side=tk.TOP, fill=tk.X)
        self.problem_icons = {}
        for advice in (False, True):
            icon = self.problem_icons[advice] = tk.PhotoImage(master=self.root, width=16, height=16)
            for x1, y1, x2, y2 in ((6, 3, 10, 13), (4, 4, 12, 12), (3, 6, 13, 10)):
                icon.put(self.PROBLEM_COLORS[advice], to=(x1, y1, x2, y2))

        self.problem_menu = tk.Menu(rows, tearoff=False)
        self.problem_menu.add_command(label="Copy", command=self.copy_problem)
        self.problem_menu.add_command(label="Copy All", command=self.copy_all_problems)
        rows.bind("<Button-1>", lambda event: rows.focus_set())
        rows.bind("<ButtonRelease-1>", self.on_problem_click)
        rows.bind("<Return>", self.on_problem_return)
        rows.bind("<Up>", lambda event: self.choose_problem(-1))
        rows.bind("<Down>", lambda event: self.choose_problem(1))
        rows.bind("<<Copy>>", self.copy_problem)
        rows.bind("<<SelectAll>>", self.select_all_problems)
        rows.bind("<Button-3>", self.show_problem_menu)
        if sys.platform == "darwin":
            rows.bind("<Button-2>", self.show_problem_menu)
            rows.bind("<Control-Button-1>", self.show_problem_menu)

    def _refresh_problems_ui(self):
        if not hasattr(self, "problem_list"):
            return
        found = [(doc, self._display_name(doc), problem) for doc in self.docs for problem in doc.problems]
        signature = tuple((id(doc), name, p["line"], p["column"], p["message"], p["hint"]) for doc, name, p in found)
        self.problems_tab.configure(text=f"Problems {len(found)}" if found else "Problems")
        self._style_bottom_tabs()
        if signature != self.problem_rows:
            self.problem_rows = signature
            self.problem_items = [(doc, problem) for doc, _name, problem in found]
            self.problem_current = None
            rows = self.problem_list
            rows.configure(state=tk.NORMAL)
            rows.delete("1.0", tk.END)
            for number, (_doc, name, problem) in enumerate(found):
                row = ("row", f"row_{number}")
                if number:
                    rows.insert(tk.END, "\n", (f"row_{number - 1}",))
                rows.image_create(tk.END, image=self.problem_icons[bool(problem.get("advice"))], padx=3)
                rows.insert(tk.END, problem["message"], row)
                code = f"  {problem['code']}" if problem["code"] else ""
                rows.insert(tk.END, f"   {name} [Ln {problem['line']}, Col {problem['column']}]{code}", (*row, "place"))
                if problem["hint"]:
                    rows.insert(tk.END, "\n", row)
                    rows.insert(tk.END, f"hint: {problem['hint']}", (*row, "hint"))
                for tag in row:  # the icon too
                    rows.tag_add(tag, f"{row[1]}.first linestart", f"{row[1]}.first")
            rows.configure(state=tk.DISABLED)
        if found:
            self.problem_empty.pack_forget()
            self.problem_holder.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        else:
            self.problem_holder.pack_forget()
            self.problem_empty.configure(text=self.problem_note)
            self.problem_empty.pack(side=tk.TOP, fill=tk.X)

    def _style_bottom_tabs(self):
        has_problems = any(not problem.get("advice") for doc in self.docs for problem in doc.problems)
        for name, label in (
            ("terminal", self.output_header_title),
            ("problems", self.problems_tab),
        ):
            if name == self.bottom_panel:
                color = "#ffffff"
            elif name == "problems" and has_problems:
                color = "#f48771"
            else:
                color = "#9d9d9d"
            label.configure(foreground=color)

    def show_bottom_panel(self, name, focus=True):
        if not hasattr(self, "problems_body"):
            return "break"
        if name != self.bottom_panel:
            old, new = (
                (self.terminal_body, self.problems_body)
                if name == "problems"
                else (self.problems_body, self.terminal_body)
            )
            old.pack_forget()
            new.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
            self.bottom_panel = name
            if name == "problems":
                self.output_clear_label.pack_forget()
            else:
                self.output_clear_label.pack(side=tk.RIGHT)
            self._style_bottom_tabs()
        if focus:
            (self.problem_list if name == "problems" else self.output).focus_set()
        return "break"

    def show_problems(self, event=None):
        self._refresh_problems_ui()
        return self.show_bottom_panel("problems")

    # ---- the rows ------------------------------------------------------------------------------------------------

    def _problem_row_at(self, event):
        """The number of the row under the pointer, or None below the last one."""
        rows = self.problem_list
        index = rows.index(f"@{event.x},{event.y}")
        line = rows.dlineinfo(index)
        if line is None or event.y >= line[1] + line[3]:
            return None
        last = len(self.problem_items) - 1  # what is behind its text has no tag
        return next((int(tag[4:]) for tag in rows.tag_names(index) if tag.startswith("row_")), last)

    def _mark_problem_row(self, number):
        rows = self.problem_list
        rows.tag_remove("current", "1.0", tk.END)
        self.problem_current = number
        if number is not None:
            first, last = f"row_{number}.first", f"row_{number}.last"
            rows.tag_add("current", first, last if number < len(self.problem_items) - 1 else tk.END)
            rows.see(f"{last} -1c")
            rows.see(first)

    def choose_problem(self, step):
        if self.problem_items:
            last = len(self.problem_items) - 1
            current = self.problem_current
            self._mark_problem_row((0 if step > 0 else last) if current is None else min(last, max(0, current + step)))
        return "break"

    def on_problem_click(self, event):
        number = self._problem_row_at(event)
        if number is not None and not self.problem_list.tag_ranges("sel"):  # the end of a drag only selects
            self._mark_problem_row(number)
            self.go_to_problem(number)

    def on_problem_return(self, event=None):
        if self.problem_current is not None:
            self.go_to_problem(self.problem_current)
        return "break"

    def show_problem_menu(self, event):
        rows = self.problem_list
        rows.focus_set()
        number = self._problem_row_at(event)
        if number is not None and not rows.tag_ranges("sel"):
            self._mark_problem_row(number)
        can_copy = bool(rows.tag_ranges("sel")) or self.problem_current is not None
        self.problem_menu.entryconfigure("Copy", state=tk.NORMAL if can_copy else tk.DISABLED)
        try:
            self.problem_menu.tk_popup(event.x_root, event.y_root)
        finally:
            self.problem_menu.grab_release()
        return "break"

    def select_all_problems(self, event=None):
        self.problem_list.tag_add("sel", "1.0", "end-1c")
        return "break"

    def copy_problem(self, event=None):
        """Copies what is selected of the list, or else the row that was chosen last."""
        if self.problem_list.tag_ranges("sel"):
            self._copy_problem_text("sel.first", "sel.last")
        elif self.problem_current is not None:
            self._copy_problem_text(f"row_{self.problem_current}.first", f"row_{self.problem_current}.last")
        return "break"

    def copy_all_problems(self):
        self._copy_problem_text("1.0", "end-1c")

    def _copy_problem_text(self, first, last):
        self.root.clipboard_clear()
        self.root.clipboard_append(self.problem_list.get(first, last).strip("\n"))
        self.status_var.set("Copied")
