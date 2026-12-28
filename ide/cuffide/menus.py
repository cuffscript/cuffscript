"""The menu bar and the keys."""

import re
import sys
import tkinter as tk


class MenuMixin:
    def _build_menu(self):
        menubar = tk.Menu(self.root)
        modifier_label = "⌘" if sys.platform == "darwin" else "Ctrl"

        file_menu = tk.Menu(menubar, tearoff=False)
        file_menu.add_command(
            label="New File", accelerator=modifier_label + "+N", command=self.new_file
        )
        file_menu.add_command(
            label="Open...", accelerator=modifier_label + "+O", command=self.open_file
        )
        file_menu.add_command(
            label="Open Folder...",
            accelerator=modifier_label + "+Shift+O",
            command=self.open_folder,
        )
        file_menu.add_separator()
        file_menu.add_command(
            label="Save", accelerator=modifier_label + "+S", command=self.save_file
        )
        file_menu.add_command(
            label="Save As...",
            accelerator=modifier_label + "+Shift+S",
            command=self.save_as_file,
        )
        file_menu.add_command(label="Copy File Path", command=self.copy_file_path)
        file_menu.add_command(
            label="Close Tab",
            accelerator=modifier_label + "+W",
            command=self.close_current_document,
        )
        file_menu.add_separator()
        file_menu.add_command(label="Exit", command=self.close_window)
        menubar.add_cascade(label="File", menu=file_menu)

        edit_menu = tk.Menu(menubar, tearoff=False)
        edit_menu.add_command(
            label="Undo", accelerator=modifier_label + "+Z", command=self.undo
        )
        redo_accelerator = modifier_label + (
            "+Shift+Z" if sys.platform == "darwin" else "+Y"
        )
        edit_menu.add_command(
            label="Redo", accelerator=redo_accelerator, command=self.redo
        )
        edit_menu.add_separator()
        edit_menu.add_command(
            label="Cut", accelerator=modifier_label + "+X", command=self.cut
        )
        edit_menu.add_command(
            label="Copy", accelerator=modifier_label + "+C", command=self.copy
        )
        edit_menu.add_command(
            label="Paste", accelerator=modifier_label + "+V", command=self.paste
        )
        edit_menu.add_command(
            label="Select All",
            accelerator=modifier_label + "+A",
            command=self.select_all,
        )
        edit_menu.add_separator()
        edit_menu.add_command(
            label="Find...", accelerator=modifier_label + "+F", command=self.find_text
        )
        edit_menu.add_command(
            label="Find Next", accelerator="F3", command=self.find_next
        )
        edit_menu.add_command(
            label="Find Previous", accelerator="Shift+F3", command=self.find_previous
        )
        edit_menu.add_command(
            label="Replace...",
            accelerator=modifier_label + "+H",
            command=self.replace_text,
        )
        edit_menu.add_command(
            label="Go to Line...",
            accelerator=modifier_label + "+G",
            command=self.go_to_line,
        )
        edit_menu.add_separator()
        edit_menu.add_command(
            label="Duplicate Line",
            accelerator=modifier_label + "+D",
            command=self.duplicate_line,
        )
        edit_menu.add_command(
            label="Delete Line",
            accelerator=modifier_label + "+Shift+K",
            command=self.delete_line,
        )
        edit_menu.add_command(
            label="Indent", accelerator="Tab", command=self.indent_selection
        )
        edit_menu.add_command(
            label="Outdent", accelerator="Shift+Tab", command=self.remove_indent
        )
        edit_menu.add_command(
            label="Toggle Comment",
            accelerator=modifier_label + "+Shift+C",
            command=self.toggle_comment,
        )
        edit_menu.add_command(
            label="Format Document",
            accelerator=("⌥⇧F" if sys.platform == "darwin" else "Shift+Alt+F"),
            command=self.format_document,
        )
        completion_label = (
            "⌥Space" if sys.platform == "darwin" else modifier_label + "+Space"
        )
        completion_alt = "⌥/" if sys.platform == "darwin" else "Alt+/"
        edit_menu.add_command(
            label="Autocomplete",
            accelerator=f"{completion_label}, {completion_alt}",
            command=self.autocomplete,
        )
        edit_menu.add_command(
            label="Show Parameters",
            accelerator=modifier_label + "+Shift+Space",
            command=self.show_parameters,
        )
        edit_menu.add_separator()
        edit_menu.add_command(label="Next Problem", accelerator="F8", command=self.next_problem)
        edit_menu.add_command(label="Previous Problem", accelerator="Shift+F8", command=lambda: self.next_problem(-1))
        edit_menu.add_command(label="Quick Fix...", accelerator=self.QUICK_FIX_KEY, command=self.quick_fix)
        menubar.add_cascade(label="Edit", menu=edit_menu)

        run_menu = tk.Menu(menubar, tearoff=False)
        run_label, stop_label = (
            ("⌘R", "⌘.") if sys.platform == "darwin" else ("F5", "Shift+F5")
        )
        run_menu.add_command(
            label="Run Script", accelerator=run_label, command=self.run_code
        )
        run_menu.add_command(
            label="Show Syntax Tree",
            command=lambda: self.run_code(command="AST"),
        )
        run_menu.add_command(
            label="Run and Show Bytecode",
            command=lambda: self.run_code(command="BYTECODE"),
        )
        run_menu.add_command(
            label="Stop", accelerator=stop_label, command=self.stop_code
        )
        run_menu.add_separator()
        run_menu.add_command(label="Clear Output", command=self.clear_output)
        menubar.add_cascade(label="Run", menu=run_menu)

        view_menu = tk.Menu(menubar, tearoff=False)
        view_menu.add_command(
            label="Explorer",
            accelerator=modifier_label + "+Shift+E",
            command=self.show_explorer,
        )
        view_menu.add_command(
            label="Search in Files",
            accelerator=modifier_label + "+Shift+F",
            command=self.search_in_files,
        )
        view_menu.add_command(
            label="Outline",
            accelerator=modifier_label + "+Shift+L",
            command=self.show_outline,
        )
        view_menu.add_command(
            label="Problems",
            accelerator=modifier_label + "+Shift+M",
            command=self.show_problems,
        )
        view_menu.add_command(
            label="Toggle Side Bar",
            accelerator=modifier_label + "+B",
            command=self.toggle_sidebar,
        )
        view_menu.add_separator()
        view_menu.add_command(
            label="Next Tab",
            accelerator="Ctrl+Tab",
            command=lambda: self.cycle_document(1),
        )
        view_menu.add_command(
            label="Previous Tab",
            accelerator="Ctrl+Shift+Tab",
            command=lambda: self.cycle_document(-1),
        )
        view_menu.add_separator()
        view_menu.add_command(
            label="Increase Font Size",
            accelerator=modifier_label + "++",
            command=lambda: self.change_font_size(1),
        )
        view_menu.add_command(
            label="Decrease Font Size",
            accelerator=modifier_label + "+-",
            command=lambda: self.change_font_size(-1),
        )
        view_menu.add_command(label="Reset Font Size", command=self.reset_font_size)
        menubar.add_cascade(label="View", menu=view_menu)

        options_menu = tk.Menu(menubar, tearoff=False)
        options_menu.add_command(label="Select Compiler...", command=self.choose_engine)
        options_menu.add_separator()
        self.theme_var = tk.StringVar(value=self.theme)
        theme_menu = tk.Menu(options_menu, tearoff=False)
        for name, label in (("light", "Light"), ("dark", "Dark")):
            theme_menu.add_radiobutton(
                label=label,
                value=name,
                variable=self.theme_var,
                command=lambda selected=name: self.apply_theme(selected),
            )
        options_menu.add_cascade(label="Theme", menu=theme_menu)
        menubar.add_cascade(label="Settings", menu=options_menu)

        help_menu = tk.Menu(menubar, tearoff=False)
        command_reference = tk.Menu(help_menu, tearoff=False)
        for name, (_handler, _usage, description) in self._command_table().items():
            details = tk.Menu(command_reference, tearoff=False)
            details.add_command(label=self._usage_text(name), state=tk.DISABLED)
            details.add_separator()
            details.add_command(label=description, state=tk.DISABLED)
            command_reference.add_cascade(label=f"%{name}", menu=details)
        help_menu.add_cascade(label="IDE Commands", menu=command_reference)
        help_menu.add_separator()
        help_menu.add_command(label="About CuffScript IDE", command=self.show_about)
        menubar.add_cascade(label="Help", menu=help_menu)

        self.root.config(menu=menubar)

    def _global_action(self, key, shift):
        table = {
            ("n", False): self.new_file,
            ("o", False): self.open_file,
            ("o", True): self.open_folder,
            ("s", False): self.save_file,
            ("s", True): self.save_as_file,
            ("w", False): self.close_current_document,
            ("b", False): self.toggle_sidebar,
            ("f", True): self.search_in_files,
            ("e", True): self.show_explorer,
            ("l", True): self.show_outline,
            ("m", True): self.show_problems,
        }
        return table.get((key, shift))

    def _bind_events(self):
        output = self.output
        output.bind("<Double-Button-1>", self.go_to_error_line)
        output.bind("<Motion>", self.on_output_motion)
        output.bind("<KeyPress>", self.on_terminal_keypress)
        output.bind("<Return>", self.submit_terminal_input)
        output.bind("<KP_Enter>", self.submit_terminal_input)
        output.bind("<BackSpace>", self.terminal_backspace)
        output.bind("<Delete>", self.terminal_delete)
        output.bind("<Button-1>", self.terminal_click)
        output.bind("<<Paste>>", self.terminal_paste)
        if sys.platform == "darwin":
            output.bind("<Command-c>", self.terminal_copy)
            output.bind("<Command-a>", self.terminal_select_all)
            output.bind("<Command-v>", self.terminal_paste)
            output.bind("<Button-2>", self.show_terminal_menu)
            output.bind("<Control-Button-1>", self.show_terminal_menu)
        else:
            output.bind("<Button-3>", self.show_terminal_menu)
            # The default middle-click pastes into the text at the pointer, which would corrupt the output.
            output.bind("<Button-2>", lambda event: "break")
            output.bind("<ButtonRelease-2>", lambda event: "break")

        modifier = "Command" if sys.platform == "darwin" else "Control"
        self.root.bind("<F5>", lambda event: self.run_code())
        self.root.bind("<F1>", lambda event: self.show_about())
        self.root.bind("<F8>", lambda event: self.next_problem())
        self.root.bind("<Shift-F8>", lambda event: self.next_problem(-1))
        self.root.bind("<Option-Return>" if sys.platform == "darwin" else "<Control-period>", self.quick_fix)
        self.root.bind("<FocusIn>", self.on_root_focus_in, add="+")
        self.root.bind("<Shift-F5>", lambda event: self.stop_code())
        if sys.platform == "darwin":
            self.root.bind("<Command-r>", lambda event: self.run_code())
            self.root.bind("<Command-period>", lambda event: self.stop_code())
        self.root.bind(f"<{modifier}-plus>", lambda event: self.change_font_size(1))
        self.root.bind(f"<{modifier}-equal>", lambda event: self.change_font_size(1))
        self.root.bind(f"<{modifier}-minus>", lambda event: self.change_font_size(-1))
        for (key, shift), action in (
            (("n", False), self.new_file),
            (("o", False), self.open_file),
            (("o", True), self.open_folder),
            (("s", False), self.save_file),
            (("s", True), self.save_as_file),
            (("w", False), self.close_current_document),
            (("b", False), self.toggle_sidebar),
            (("f", True), self.search_in_files),
            (("e", True), self.show_explorer),
            (("l", True), self.show_outline),
            (("m", True), self.show_problems),
        ):
            sequence = f"<{modifier}-Shift-{key}>" if shift else f"<{modifier}-{key}>"
            self._bind_shortcut(self.root, sequence, action)
        for sequence, step in self._tab_cycle_sequences():
            try:
                self.root.bind(sequence, lambda event, s=step: self.cycle_document(s))
            except tk.TclError:
                pass

    @staticmethod
    def _bind_shortcut(widget, sequence, action):
        """Binds the keys to `action`. A letter is bound in both cases, since Caps Lock changes the one Tk reports; a
        shortcut without Shift is then told by the event from the same letter with Shift."""
        shift = "Shift-" in sequence

        def handler(event):
            if letter and not shift and isinstance(event.state, int) and event.state & 0x1:
                return None
            action()
            return "break"

        letter = re.search(r"-([A-Za-z])>$", sequence)
        if letter is None:
            widget.bind(sequence, handler)
            return
        for case in (str.lower, str.upper):
            widget.bind(f"{sequence[: letter.start(1)]}{case(letter.group(1))}>", handler)

    @staticmethod
    def _tab_cycle_sequences():
        return (
            ("<Control-Tab>", 1),
            ("<Control-Shift-Tab>", -1),
            ("<Control-ISO_Left_Tab>", -1),
            ("<Control-Next>", 1),
            ("<Control-Prior>", -1),
        )
