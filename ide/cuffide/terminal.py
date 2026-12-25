"""The terminal: its text, colours and the line that is typed."""

import re
import sys
import tkinter as tk
from tkinter import ttk


class TerminalMixin:
    MAX_OUTPUT_LINES = 20000
    ANSI_PATTERN = re.compile(r"\x1b\[([0-9;?]*)([A-Za-z])")
    ANSI_COLORS = {
        30: "#666666",
        31: "#cd3131",
        32: "#0dbc79",
        33: "#e5e510",
        34: "#2472c8",
        35: "#bc3fbc",
        36: "#11a8cd",
        37: "#e5e5e5",
        90: "#808080",
        91: "#f14c4c",
        92: "#23d18b",
        93: "#f5f543",
        94: "#3b8eea",
        95: "#d670d6",
        96: "#29b8db",
        97: "#ffffff",
    }
    CONTROL_PATTERN = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]")

    def _init_terminal(self):
        self.input_history = []
        self.command_history = []
        self.history_index = 0
        self.history_draft = ""
        self.command_input_active = False
        self.command_override = None
        self.ansi_color = None
        self.ansi_tail = ""
        self.ansi_tags = set()
        self.carriage_return = False

    def _build_output_area(self):
        output_frame = tk.Frame(self.paned, background="#1e1e1e")
        header = tk.Frame(output_frame, background="#252526")
        header.pack(side=tk.TOP, fill=tk.X)
        self.output_header_title = tk.Label(
            header,
            text="Terminal",
            background="#252526",
            foreground="#e7e7e7",
            padx=12,
            pady=5,
        )
        self.output_header_title.pack(side=tk.LEFT)
        self.output_header = header
        self.output_header_title.configure(cursor="hand2")
        self.output_header_title.bind(
            "<Button-1>", lambda event: self.show_bottom_panel("terminal")
        )
        self.problems_tab = tk.Label(
            header,
            text="Problems",
            background="#252526",
            foreground="#9d9d9d",
            padx=12,
            pady=5,
            cursor="hand2",
        )
        self.problems_tab.pack(side=tk.LEFT)
        self.problems_tab.bind(
            "<Button-1>", lambda event: self.show_bottom_panel("problems")
        )
        clear_label = tk.Label(
            header,
            text="Clear",
            background="#252526",
            foreground="#9d9d9d",
            padx=12,
            cursor="hand2",
        )
        self.output_clear_label = clear_label
        clear_label.pack(side=tk.RIGHT)
        clear_label.bind("<Button-1>", lambda event: self.clear_output())
        body = tk.Frame(output_frame, background="#1e1e1e")
        body.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        self.terminal_body = body
        self.output = tk.Text(
            body,
            wrap=tk.CHAR,
            font=(self.font_family, 11),
            background="#1e1e1e",
            foreground="#cccccc",
            insertbackground="#1e1e1e",
            insertofftime=0,
            selectbackground="#264f78",
            selectforeground="#ffffff",
            borderwidth=0,
            highlightthickness=0,
            padx=10,
            pady=6,
            undo=False,
            cursor="xterm",
        )
        try:
            self.output.configure(blockcursor=True)
        except tk.TclError:
            pass
        self.output.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        output_scrollbar = ttk.Scrollbar(
            body,
            orient=tk.VERTICAL,
            command=self.output.yview,
            style="IDE.Vertical.TScrollbar",
        )
        output_scrollbar.pack(side=tk.RIGHT, fill=tk.Y)
        self.output.config(yscrollcommand=output_scrollbar.set)
        self.output.tag_configure("error", foreground="#f48771")
        self.output.tag_configure("prompt", foreground="#23d18b")
        self.output.tag_configure("success", foreground="#cccccc")
        self.output.tag_configure("input", foreground="#cccccc")
        self.output.tag_configure("hint", foreground="#808080")
        self.terminal_menu = tk.Menu(self.output, tearoff=False)
        self.terminal_menu.add_command(label="Copy", command=self.terminal_copy)
        self.terminal_menu.add_command(label="Paste", command=self.terminal_paste)
        self.terminal_menu.add_command(
            label="Select All",
            command=lambda: self.terminal_select_all(everything=True),
        )
        self.terminal_menu.add_separator()
        self.terminal_menu.add_command(label="Clear", command=self.clear_output)
        self._build_problems_body(output_frame)
        self._style_bottom_tabs()
        self.paned.add(output_frame, height=250, minsize=135, stretch="never")

    def _set_output(self, text="", tag=None, append=False):
        if not hasattr(self, "output"):
            return
        if not append:
            self.output.delete("1.0", tk.END)
            self.carriage_return = False
        if text:
            self.output.insert(tk.END, text, tag or ())
        self.output.see(tk.END)
        self.output.mark_set(tk.INSERT, tk.END)

    def set_terminal_cursor(self, active):
        self.output.configure(insertbackground="#cccccc" if active else "#1e1e1e")

    def clear_output(self):
        # The Clear button and menu items type %CLEAR like any other command.
        return self._issue_command("%CLEAR", direct=self.terminal_clear_screen)

    def _issue_command(self, text, override=None, replayable=True, direct=None):
        """Type a command into the terminal and submit it, so what the IDE does for the user is
        also what the user could have typed. While a program owns the terminal, run direct()
        instead (when there is one)."""
        self.show_bottom_panel("terminal", focus=False)
        if self.running:
            if direct is not None:
                direct()
            else:
                self.status_var.set(
                    "Wait for the running program to finish, or stop it"
                )
            return "break"
        pending = ""
        if self.command_input_active:
            pending = self.output.get("terminal_input_start", "end-1c")
        else:
            self._prepare_command_input()
        self.command_override = (override, replayable) if override else None
        self.output.delete("terminal_input_start", "end-1c")
        self.output.insert("end-1c", text)
        self.output.mark_set(tk.INSERT, "end-1c")
        result = self.submit_terminal_input()
        if pending and self.command_input_active and not self.running:
            self.output.insert("end-1c", pending)
            self.output.mark_set(tk.INSERT, "end-1c")
        return result

    def _ansi_tag(self, color):
        name = "ansi_" + color[1:]
        if name not in self.ansi_tags:
            self.output.tag_configure(name, foreground=color)
            self.ansi_tags.add(name)
        return name

    def _xterm_color(self, index):
        if index < 8:
            return self.ANSI_COLORS[30 + index]
        if index < 16:
            return self.ANSI_COLORS[90 + index - 8]
        if index < 232:
            index -= 16
            levels = [
                0 if value == 0 else 55 + 40 * value
                for value in (index // 36, (index // 6) % 6, index % 6)
            ]
            return "#%02x%02x%02x" % tuple(levels)
        if index < 256:
            level = 8 + (index - 232) * 10
            return "#%02x%02x%02x" % (level, level, level)
        return None

    def _apply_sgr(self, params):
        codes = (
            [int(part) if part.isdigit() else 0 for part in params.split(";")]
            if params
            else [0]
        )
        i = 0
        while i < len(codes):
            code = codes[i]
            if code in (0, 39):
                self.ansi_color = None
            elif code in self.ANSI_COLORS:
                self.ansi_color = self.ANSI_COLORS[code]
            elif code in (38, 48):
                if i + 2 < len(codes) and codes[i + 1] == 5:
                    if code == 38:
                        self.ansi_color = self._xterm_color(codes[i + 2])
                    i += 2
                elif i + 4 < len(codes) and codes[i + 1] == 2:
                    if code == 38:
                        red, green, blue = (
                            min(255, (min(value, 255) >> 5) * 37)
                            for value in codes[i + 2 : i + 5]
                        )
                        self.ansi_color = "#%02x%02x%02x" % (red, green, blue)
                    i += 4
                else:
                    break
            i += 1

    def _apply_escape(self, params, final):
        if final == "m":
            self._apply_sgr(params)
        elif final == "K":
            if params in ("1", "2"):
                self.output.delete("end-1c linestart", "end-1c")
        elif final == "J":
            if params in ("2", "3"):
                self.output.delete("1.0", "end-1c")

    def _terminal_text(self, segment, tag):
        segment = self.CONTROL_PATTERN.sub("", segment)
        if not segment:
            return
        names = []
        if tag:
            names.append(tag)
        if self.ansi_color:
            names.append(self._ansi_tag(self.ansi_color))
        tags = tuple(names)
        for part in re.split(r"(\r\n|\r|\n)", segment):
            if not part:
                continue
            if part == "\r":
                self.carriage_return = True
            elif part in ("\n", "\r\n"):
                self.carriage_return = False
                self.output.insert("end-1c", "\n", tags)
            else:
                if self.carriage_return:
                    self.carriage_return = False
                    self.output.delete("end-1c linestart", "end-1c")
                self.output.insert("end-1c", part, tags)

    def _terminal_write(self, text, tag=None):
        if not text:
            return
        if self.temp_arg:
            text = text.replace(self.temp_arg, "current code")
        if self.temp_path:
            text = text.replace(str(self.temp_path), "current code")
        text = self.ansi_tail + text
        self.ansi_tail = ""
        cut = text.rfind("\x1b")
        if cut != -1 and re.fullmatch(r"\x1b(\[[0-9;?]*)?", text[cut:]):
            self.ansi_tail = text[cut:]
            text = text[:cut]
            if not text:
                return
        at_bottom = self.output.yview()[1] >= 0.999
        pending_input = ""
        if self._input_enabled():
            try:
                pending_input = self.output.get("terminal_input_start", "end-1c")
                self.output.delete("terminal_input_start", "end-1c")
            except tk.TclError:
                pending_input = ""
        position = 0
        for match in self.ANSI_PATTERN.finditer(text):
            self._terminal_text(text[position : match.start()], tag)
            self._apply_escape(match.group(1), match.group(2))
            position = match.end()
        self._terminal_text(text[position:], tag)
        if self._input_enabled():
            self.output.mark_set("terminal_input_start", "end-1c")
            self.output.mark_gravity("terminal_input_start", "left")
            if pending_input:
                self.output.insert("end-1c", pending_input)
        overflow = (
            int(self.output.index("end-1c").split(".")[0]) - self.MAX_OUTPUT_LINES
        )
        if overflow > 0:
            self.output.delete("1.0", f"{overflow + 1}.0")
        self.output.mark_set(tk.INSERT, "end-1c")
        if at_bottom:
            self.output.see(tk.END)

    def _input_enabled(self):
        return self.running or self.command_input_active

    def _prepare_command_input(self, prefill=""):
        if self.running or self.command_input_active:
            return
        output = self.output
        if output.index("end-1c") != "1.0" and output.get("end-2c", "end-1c") != "\n":
            output.insert("end-1c", "\n")
        output.insert("end-1c", "> ")
        output.mark_set("terminal_input_start", "end-1c")
        output.mark_gravity("terminal_input_start", "left")
        if prefill:
            output.insert("end-1c", prefill)
        output.mark_set(tk.INSERT, "end-1c")
        self.command_input_active = True
        self.history_index = len(self.command_history)
        self.history_draft = ""
        self.set_terminal_cursor(True)
        output.see(tk.END)

    def terminal_copy(self, event=None):
        try:
            selected = self.output.get("sel.first", "sel.last")
        except tk.TclError:
            return "break"
        self.root.clipboard_clear()
        self.root.clipboard_append(selected)
        return "break"

    def terminal_select_all(self, event=None, everything=False):
        self.output.tag_remove("sel", "1.0", tk.END)
        if self._input_enabled() and not everything:
            self.output.tag_add("sel", "terminal_input_start", "end-1c")
        else:
            self.output.tag_add("sel", "1.0", "end-1c")
        return "break"

    def terminal_cut(self, event=None):
        self.terminal_copy()
        if self._input_enabled():
            self._delete_input_selection()
        return "break"

    def _input_selection(self):
        """The part of the selection inside the line being typed, as (first, last), or None."""
        try:
            first = self.output.index("sel.first")
            last = self.output.index("sel.last")
            start = self.output.index("terminal_input_start")
        except tk.TclError:
            return None
        if self.output.compare(first, "<", start):
            first = start
        end = self.output.index("end-1c")
        if self.output.compare(last, ">", end):
            last = end
        if self.output.compare(first, ">=", last):
            return None
        return first, last

    def _delete_input_selection(self):
        """Deletes what is selected of the line being typed and leaves the caret there; True when anything was. The
        selection is dropped either way, so a key that replaces a selection never reaches into earlier output."""
        span = self._input_selection() if self._input_enabled() else None
        self.output.tag_remove("sel", "1.0", tk.END)
        if span is None:
            return False
        self.output.delete(*span)
        self.output.mark_set(tk.INSERT, span[0])
        return True

    def _input_word_start(self):
        """Where the word before the caret begins, spaces before the caret included, but not before the line."""
        before = self.output.get("terminal_input_start", tk.INSERT)
        at = len(before.rstrip())
        while at > 0 and not before[at - 1].isspace():
            at -= 1
        return f"terminal_input_start+{at}c"

    def _input_word_end(self):
        """Where the word after the caret ends, spaces after the caret included."""
        after = self.output.get(tk.INSERT, "end-1c")
        at = len(after) - len(after.lstrip())
        while at < len(after) and not after[at].isspace():
            at += 1
        return f"insert+{at}c"

    def terminal_paste(self, event=None):
        if not self._input_enabled():
            return "break"
        try:
            text = self.root.clipboard_get()
        except tk.TclError:
            return "break"
        parts = text.replace("\r\n", "\n").replace("\r", "\n").split("\n")
        self._delete_input_selection()
        try:
            if self.output.compare(tk.INSERT, "<", "terminal_input_start"):
                self.output.mark_set(tk.INSERT, "end-1c")
        except tk.TclError:
            self.output.mark_set(tk.INSERT, "end-1c")
        for index, part in enumerate(parts):
            if index > 0:
                self.output.mark_set(tk.INSERT, "end-1c")
            if part and self._input_enabled():
                self.output.insert(tk.INSERT, part)
            if index < len(parts) - 1:
                self.submit_terminal_input()
        self.output.see(tk.END)
        return "break"

    def show_terminal_menu(self, event):
        has_selection = bool(self.output.tag_ranges("sel"))
        self.terminal_menu.entryconfigure(
            0, state=tk.NORMAL if has_selection else tk.DISABLED
        )
        self.terminal_menu.entryconfigure(
            1, state=tk.NORMAL if self._input_enabled() else tk.DISABLED
        )
        try:
            self.terminal_menu.tk_popup(event.x_root, event.y_root)
        finally:
            self.terminal_menu.grab_release()
        return "break"

    def terminal_clear_screen(self):
        pending = ""
        if self._input_enabled():
            try:
                pending = self.output.get("terminal_input_start", "end-1c")
            except tk.TclError:
                pending = ""
        was_running = self.running
        self._set_output("")
        if was_running:
            self.output.mark_set("terminal_input_start", "end-1c")
            self.output.mark_gravity("terminal_input_start", "left")
            if pending:
                self.output.insert("end-1c", pending)
        else:
            self.command_input_active = False
            self._prepare_command_input(pending)
        return "break"

    def _history(self):
        return self.input_history if self.running else self.command_history

    def history_navigate(self, direction):
        history = self._history()
        if not history:
            return "break"
        if self.history_index >= len(history):
            if direction > 0:
                return "break"
            self.history_draft = self.output.get("terminal_input_start", "end-1c")
        self.history_index = max(0, min(len(history), self.history_index + direction))
        text = (
            self.history_draft
            if self.history_index == len(history)
            else history[self.history_index]
        )
        self.output.delete("terminal_input_start", "end-1c")
        self.output.insert("end-1c", text)
        self.output.mark_set(tk.INSERT, "end-1c")
        self.output.see(tk.END)
        return "break"

    def terminal_send_eof(self):
        if self.process is not None and self.process.poll() is None:
            self.stdin_queue.put(None)
            self.status_var.set("Sent end-of-file (EOF)")
        return "break"

    def on_terminal_keypress(self, event):
        shortcut_mask = 0x8 if sys.platform == "darwin" else 0x4
        control = bool(event.state & 0x4)
        shift = bool(event.state & 0x1)
        key = event.keysym.lower()
        if event.state & shortcut_mask:
            action = self._global_action(key, shift)
            if action is not None:
                action()
                return "break"
            if key == "tab":
                return self.cycle_document(-1 if shift else 1)
        if control and key == "c":
            try:
                selected = self.output.get("sel.first", "sel.last")
            except tk.TclError:
                selected = ""
            if selected:
                self.root.clipboard_clear()
                self.root.clipboard_append(selected)
                return "break"
            if self.running:
                self.stop_code()
                return "break"
            if self.command_input_active:
                self.output.delete("terminal_input_start", "end-1c")
                return "break"
        if control and key == "x":
            return self.terminal_cut()
        if control and key == "l":
            return self.terminal_clear_screen()
        if event.keysym in ("Prior", "Next"):
            self.output.yview_scroll(-1 if event.keysym == "Prior" else 1, "pages")
            return "break"
        if not self._input_enabled():
            if control and key == "a":
                return self.terminal_select_all()
            if control and key == "c":
                return None
            return "break"
        try:
            if self.output.compare(tk.INSERT, "<", "terminal_input_start"):
                self.output.mark_set(tk.INSERT, "end-1c")
        except tk.TclError:
            self.output.mark_set("terminal_input_start", "end-1c")
            self.output.mark_set(tk.INSERT, "end-1c")
        if event.keysym == "Tab" and self.command_input_active:
            return self.terminal_complete()
        if event.keysym == "Up":
            return self.history_navigate(-1)
        if event.keysym == "Down":
            return self.history_navigate(1)
        if control and key == "u":
            self.output.delete("terminal_input_start", tk.INSERT)
            return "break"
        if control and key == "d":
            if self.running and not self.output.get("terminal_input_start", "end-1c"):
                return self.terminal_send_eof()
            return "break"
        if control and key == "a":
            return self.terminal_select_all()
        if control and key == "h":
            return self.terminal_backspace(event)
        if control and key == "t":
            # Tk's transpose key swaps the character before the caret, which at the start of the line is the prompt.
            return "break"
        if event.keysym == "Escape":
            self.output.tag_remove("sel", "1.0", tk.END)
            return "break"
        if event.keysym in ("Home", "End"):
            target = "terminal_input_start" if event.keysym == "Home" else "end-1c"
            self.output.tag_remove("sel", "1.0", tk.END)
            if shift:
                first, last = sorted((self.output.index(tk.INSERT), self.output.index(target)),
                                     key=lambda index: tuple(map(int, index.split("."))))
                self.output.tag_add("sel", first, last)
            self.output.mark_set(tk.INSERT, target)
            return "break"
        if event.keysym in ("Left", "Right") and control:
            self.output.tag_remove("sel", "1.0", tk.END)
            self.output.mark_set(tk.INSERT, self._input_word_start() if event.keysym == "Left" else self._input_word_end())
            return "break"
        if event.keysym == "Left" and self.output.compare(
            tk.INSERT, "<=", "terminal_input_start"
        ):
            return "break"
        if event.char and event.char >= " " and not control:
            # The character replaces what is selected of the line; any earlier output selected stays as it is.
            self._delete_input_selection()
            self.output.see(tk.END)
        return None

    def terminal_click(self, event):
        if self._input_enabled():
            # A click inside the line being typed puts the caret there; anywhere above, at the end of the line.
            self.root.after_idle(self._keep_caret_in_input)

    def _keep_caret_in_input(self):
        try:
            if self.output.compare(tk.INSERT, "<", "terminal_input_start"):
                self.output.mark_set(tk.INSERT, "end-1c")
        except tk.TclError:
            pass

    def terminal_backspace(self, event=None):
        """Deletes the selected part of the line, or else the character before the caret (the word, with Ctrl)."""
        if not self._input_enabled():
            return "break"
        try:
            if self._delete_input_selection():
                return "break"
            if self.output.compare(tk.INSERT, "<=", "terminal_input_start"):
                return "break"
            word = event is not None and bool(event.state & 0x4) and event.keysym == "BackSpace"
            self.output.delete(self._input_word_start() if word else "insert-1c", tk.INSERT)
        except tk.TclError:
            pass
        return "break"

    def terminal_delete(self, event=None):
        """Deletes the selected part of the line, or else the character after the caret (the word, with Ctrl)."""
        if not self._input_enabled():
            return "break"
        try:
            if self._delete_input_selection():
                return "break"
            if self.output.compare(tk.INSERT, "<", "terminal_input_start"):
                self.output.mark_set(tk.INSERT, "end-1c")
            if event is not None and event.state & 0x4:
                self.output.delete(tk.INSERT, self._input_word_end())
            elif self.output.compare(tk.INSERT, "<", "end-1c"):
                self.output.delete(tk.INSERT)
        except tk.TclError:
            pass
        return "break"

    def submit_terminal_input(self, event=None):
        if self.command_input_active and not self.running:
            value = self.output.get("terminal_input_start", "end-1c")
            self.output.insert("end-1c", "\n")
            self.command_input_active = False
            self.output.mark_set("terminal_input_start", "end-1c")
            self.output.mark_gravity("terminal_input_start", "left")
            self.output.mark_set(tk.INSERT, "end-1c")
            # F5 echoes a full command but runs the current tab; only a command that names a real
            # file is worth recalling from history.
            override, replayable = self.command_override or (None, True)
            self.command_override = None
            if (
                value.strip()
                and replayable
                and (not self.command_history or self.command_history[-1] != value)
            ):
                self.command_history.append(value)
                del self.command_history[:-200]
            self.run_shell_command(value, override)
            return "break"
        if not self.running:
            return "break"
        process = self.process
        try:
            value = self.output.get("terminal_input_start", "end-1c")
            self.output.insert("end-1c", "\n")
            self.output.mark_set("terminal_input_start", "end-1c")
            self.output.mark_gravity("terminal_input_start", "left")
            self.output.mark_set(tk.INSERT, "end-1c")
            if value.strip() and (
                not self.input_history or self.input_history[-1] != value
            ):
                self.input_history.append(value)
                del self.input_history[:-200]
            self.history_index = len(self.input_history)
            self.history_draft = ""
            if process is None:
                self.pending_input_lines.append(value)
            elif process.poll() is not None:
                self.status_var.set("The program is no longer accepting input")
            else:
                self.stdin_queue.put(value)
            self.output.see(tk.END)
        except (BrokenPipeError, OSError, ValueError):
            self.status_var.set("The program is no longer accepting input")
        return "break"
