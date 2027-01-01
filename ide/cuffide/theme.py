"""Colours and fonts."""

import os
import sys
import tkinter as tk
from tkinter import ttk
from tkinter import font as tkfont


class ThemeMixin:
    TAB_BAR_BG = "#ececec"
    TAB_ACTIVE_BG = "#ffffff"
    TAB_ACCENT = "#005fb8"

    def _init_theme(self):
        self.font_size = 12
        self.font_family = self.available_monospace_font()
        self.theme = "light"

    def available_monospace_font(self):
        if os.name == "nt":
            candidates = (
                "D2Coding",
                "NanumGothicCoding",
                "Cascadia Mono",
                "Consolas",
                "Courier New",
            )
        elif sys.platform == "darwin":
            candidates = ("D2Coding", "NanumGothicCoding", "Menlo", "Monaco", "Courier")
        else:
            candidates = (
                "D2Coding",
                "NanumGothicCoding",
                "DejaVu Sans Mono",
                "Liberation Mono",
                "Noto Sans Mono",
                "Ubuntu Mono",
                "Monospace",
            )
        try:
            available = set(self.root.tk.call("font", "families"))
            for candidate in candidates:
                if candidate in available:
                    return candidate
        except tk.TclError:
            pass
        return "TkFixedFont"

    def _comment_font(self):
        """Italic comments, unless the italic face is taller than the regular one: a taller line
        would push the code below out of step with the line-number gutter."""
        italic = (self.font_family, self.font_size, "italic")
        try:
            regular = tkfont.Font(family=self.font_family, size=self.font_size)
            slanted = tkfont.Font(
                family=self.font_family, size=self.font_size, slant="italic"
            )
            if regular.metrics("linespace") != slanted.metrics("linespace"):
                return (self.font_family, self.font_size)
        except Exception:
            pass
        return italic

    def _configure_syntax_tags(self, editor):
        dark = self.theme == "dark"
        editor.tag_configure("keyword", foreground="#c586c0" if dark else "#7b3fb5")
        editor.tag_configure("builtin", foreground="#4ec9b0" if dark else "#087e8b")
        editor.tag_configure("type", foreground="#dcdcaa" if dark else "#986801")
        editor.tag_configure("string", foreground="#ce9178" if dark else "#188038")
        editor.tag_configure("pattern", foreground="#d7aefb" if dark else "#a142f4")
        editor.tag_configure(
            "comment",
            foreground="#7f848e" if dark else "#8c959f",
            font=self._comment_font(),
        )
        editor.tag_configure("number", foreground="#b5cea8" if dark else "#b05a00")
        editor.tag_configure("function", foreground="#9cdcfe" if dark else "#005cc5")
        editor.tag_configure("operator", foreground="#d4d4d4" if dark else "#d14b72")
        editor.tag_configure("error_line", background="#4b2929" if dark else "#fff1f0")
        editor.tag_configure(
            "bracket_match",
            background="#3a3d41" if dark else "#e8eef7",
            foreground="#ffffff" if dark else "#111111",
        )
        for advice, tag in enumerate(("problem", "advice")):
            try:
                editor.tag_configure(tag, underline=True, underlinefg=self.PROBLEM_COLORS[advice])
            except tk.TclError:
                editor.tag_configure(tag, underline=True)
        editor.tag_raise("comment")
        editor.tag_configure("search_match", background=self.FIND_MATCH_BG)
        editor.tag_configure("search_current", background=self.FIND_CURRENT_BG)

    def apply_theme(self, theme):
        self.theme = theme if theme in ("light", "dark") else "light"
        self.close_hint()
        self.close_problem_tip()
        if hasattr(self, "theme_var"):
            self.theme_var.set(self.theme)
        dark = self.theme == "dark"
        backgrounds = (
            {
                "#ffffff": "#1e1e1e",
                "#f2f3f5": "#252526",
                "#ececec": "#2d2d30",
                "#f3f3f3": "#252526",
                "#d8d8d8": "#3e3e42",
                "#e0e0e0": "#3e3e42",
                "#252526": "#252526",
                "#1e1e1e": "#1e1e1e",
            }
            if dark
            else {
                "#1e1e1e": "#ffffff",
                "#252526": "#f3f3f3",
                "#2d2d30": "#ececec",
                "#3e3e42": "#d8d8d8",
            }
        )
        foregrounds = (
            {
                "#24292f": "#d4d4d4",
                "#222222": "#d4d4d4",
                "#333333": "#d4d4d4",
                "#6f6f6f": "#a0a0a0",
                "#9299a3": "#858585",
                "#000000": "#ffffff",
            }
            if dark
            else {"#d4d4d4": "#24292f", "#a0a0a0": "#6f6f6f", "#858585": "#9299a3"}
        )

        def recolor(widget):
            for option, colors in (
                ("background", backgrounds),
                ("foreground", foregrounds),
            ):
                try:
                    current = str(widget.cget(option)).lower()
                    if current in colors:
                        widget.configure(**{option: colors[current]})
                except (tk.TclError, TypeError):
                    pass
            if isinstance(widget, tk.Text):
                try:
                    widget.configure(
                        insertbackground="#d4d4d4" if dark else "#24292f",
                        selectbackground="#264f78" if dark else "#cce5ff",
                        selectforeground="#ffffff" if dark else "#172b4d",
                    )
                except tk.TclError:
                    pass
            for child in widget.winfo_children():
                recolor(child)

        recolor(self.root)
        self.root.configure(background="#1e1e1e" if dark else "#ffffff")
        self._style_activity_bar()
        self._style_side_panels()
        self.TAB_BAR_BG = "#2d2d30" if dark else "#ececec"
        self.TAB_ACTIVE_BG = "#1e1e1e" if dark else "#ffffff"
        self.FIND_BAR_BG = "#252526" if dark else "#f3f3f3"
        self.FIND_MATCH_BG = "#614a18" if dark else "#fff3b0"
        self.FIND_CURRENT_BG = "#805b30" if dark else "#ffb86b"
        self.FIND_ERROR_BG = "#4b2929" if dark else "#fde7e9"
        ttk_style = ttk.Style(self.root)
        ttk_style.configure("TFrame", background="#252526" if dark else "#f3f3f3")
        ttk_style.configure(
            "TLabel",
            background="#252526" if dark else "#f3f3f3",
            foreground="#d4d4d4" if dark else "#24292f",
        )
        ttk_style.configure(
            "TButton",
            background="#3c3c3c" if dark else "#f0f0f0",
            foreground="#f1f1f1" if dark else "#24292f",
        )
        ttk_style.map(
            "TButton",
            background=[("active", "#505050" if dark else "#e4e4e4")],
        )
        ttk_style.configure(
            "TCheckbutton",
            background="#252526" if dark else "#f3f3f3",
            foreground="#d4d4d4" if dark else "#24292f",
        )
        ttk_style.configure(
            "Toolbutton",
            background="#252526" if dark else "#f3f3f3",
            foreground="#d4d4d4" if dark else "#24292f",
        )
        scrollbar_background = "#555555" if dark else "#c4c7cc"
        scrollbar_trough = "#252526" if dark else "#f0f1f3"
        scrollbar_border = "#252526" if dark else "#e2e4e8"
        for style_name in ("IDE.Vertical.TScrollbar", "IDE.Horizontal.TScrollbar"):
            ttk_style.configure(
                style_name,
                background=scrollbar_background,
                darkcolor=scrollbar_background,
                lightcolor=scrollbar_background,
                troughcolor=scrollbar_trough,
                bordercolor=scrollbar_border,
                arrowcolor="#d4d4d4" if dark else "#62666d",
                borderwidth=0,
                relief=tk.FLAT,
            )
            ttk_style.map(
                style_name,
                background=[
                    ("active", "#707070" if dark else "#aeb3ba"),
                    ("pressed", "#858585" if dark else "#9298a1"),
                ],
            )
        ttk_style.configure(
            "Explorer.Treeview",
            background="#252526" if dark else "#f3f3f3",
            fieldbackground="#252526" if dark else "#f3f3f3",
            foreground="#d4d4d4" if dark else "#333333",
        )
        ttk_style.map(
            "Explorer.Treeview",
            background=[("selected", "#37373d" if dark else "#e4e6f1")],
            foreground=[("selected", "#ffffff" if dark else "#000000")],
        )
        if hasattr(self, "tab_strip"):
            self.tab_strip.configure(background=self.TAB_BAR_BG)
            self.tab_area.configure(background=self.TAB_BAR_BG)
            self.tab_canvas.configure(background=self.TAB_BAR_BG)
            self.tab_list_button.configure(
                background=self.TAB_BAR_BG,
                foreground="#a0a0a0" if dark else "#6f6f6f",
            )
            self.update_tab_scroll_region()
            for doc in self.docs:
                self._refresh_tab(doc)
                doc.gutter_spacer.configure(background="#252526" if dark else "#f2f3f5")
                doc.line_numbers.configure(
                    background="#252526" if dark else "#f2f3f5",
                    foreground="#858585" if dark else "#9299a3",
                )
                doc.editor.configure(
                    background="#1e1e1e" if dark else "#ffffff",
                    foreground="#d4d4d4" if dark else "#24292f",
                )
                self._configure_syntax_tags(doc.editor)
            if hasattr(self, "output"):
                for text in (self.output, self.problem_list):  # dark in both themes
                    text.configure(
                        background="#1e1e1e",
                        foreground="#cccccc",
                        selectbackground="#264f78",
                        selectforeground="#ffffff",
                    )
                self.set_terminal_cursor(self._input_enabled())
                self.output_header.configure(background="#252526")
                self.output_header_title.configure(
                    background="#252526", foreground="#e7e7e7"
                )
                self.output_clear_label.configure(
                    background="#252526", foreground="#9d9d9d"
                )
                self.problems_tab.configure(background="#252526")
                for frame in (
                    self.output_header.master,
                    self.terminal_body,
                    self.problems_body,
                    self.problem_holder,
                    self.problem_empty,
                ):
                    frame.configure(background="#1e1e1e")
                self._style_bottom_tabs()
            if hasattr(self, "find_bar"):
                self.find_bar.configure(background=self.FIND_BAR_BG)
                self.replace_row.configure(background=self.FIND_BAR_BG)
            if hasattr(self, "empty_folder_button"):
                self.empty_folder_button.configure(
                    background="#3c3c3c" if dark else "#f0f0f0",
                    foreground="#f1f1f1" if dark else "#24292f",
                    activebackground="#505050" if dark else "#e4e4e4",
                    activeforeground="#ffffff" if dark else "#24292f",
                )

    def _line_height(self):
        return tkfont.Font(root=self.root, family=self.font_family, size=self.font_size).metrics("linespace")

    def _tab_width(self):
        return (
            tkfont.Font(
                root=self.root, family=self.font_family, size=self.font_size
            ).measure("0")
            * 4
        )

    def _apply_font(self):
        font = (self.font_family, self.font_size)
        tabs = (self._tab_width(),)
        self.close_hint()
        for doc in self.docs:
            doc.editor.configure(font=font, tabs=tabs)
            doc.line_numbers.configure(font=font)
            doc.editor.tag_configure("comment", font=self._comment_font())

    def change_font_size(self, amount):
        self.font_size = max(8, min(28, self.font_size + amount))
        self._apply_font()

    def reset_font_size(self):
        self.font_size = 12
        self._apply_font()
