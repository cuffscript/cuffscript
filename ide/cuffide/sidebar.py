"""The side bar: the strip of icons, and the panels it switches between."""

import sys
import tkinter as tk
from tkinter import ttk


class SidebarMixin:
    ACTIVITY_WIDTH = 44
    SIDE_PANELS = (
        ("explorer", "Explorer"),
        ("search", "Search"),
        ("outline", "Outline"),
    )

    def _init_sidebar(self):
        self.sidebar_visible = True
        self.side_panel = "explorer"

    def _build_sidebar(self):
        panel = "#f3f3f3"
        muted = "#6f6f6f"
        self.sidebar = tk.Frame(self.main_split, background=panel)
        self.explorer_panel = tk.Frame(self.sidebar, background=panel)
        header = tk.Frame(self.explorer_panel, background=panel)
        header.pack(side=tk.TOP, fill=tk.X, padx=12, pady=(10, 6))
        tk.Label(header, text="Explorer", background=panel, foreground=muted).pack(
            side=tk.LEFT
        )
        for text, command in (
            ("Refresh", self.refresh_tree),
            ("Open Folder", self.open_folder),
        ):
            link = tk.Label(
                header, text=text, background=panel, foreground=muted, cursor="hand2"
            )
            link.pack(side=tk.RIGHT, padx=(10, 0))
            link.bind("<Button-1>", lambda event, action=command: action())
            link.bind(
                "<Enter>",
                lambda event, widget=link: widget.configure(foreground="#005fb8"),
            )
            link.bind(
                "<Leave>", lambda event, widget=link: widget.configure(foreground=muted)
            )
        tk.Frame(self.explorer_panel, background="#e0e0e0", height=1).pack(
            side=tk.TOP, fill=tk.X
        )

        body = tk.Frame(self.explorer_panel, background=panel)
        body.pack(side=tk.TOP, fill=tk.BOTH, expand=True)

        self._make_icons()
        style = ttk.Style(self.root)
        style.configure(
            "Explorer.Treeview",
            background=panel,
            fieldbackground=panel,
            foreground="#333333",
            borderwidth=0,
            rowheight=24,
        )
        style.map(
            "Explorer.Treeview",
            background=[("selected", "#e4e6f1")],
            foreground=[("selected", "#000000")],
        )
        try:
            style.layout(
                "Explorer.Treeview", [("Treeview.treearea", {"sticky": "nswe"})]
            )
        except tk.TclError:
            pass
        self.tree_view = tk.Frame(body, background=panel)
        self.tree = ttk.Treeview(
            self.tree_view,
            show="tree",
            selectmode="extended",
            style="Explorer.Treeview",
        )
        tree_scrollbar = ttk.Scrollbar(
            self.tree_view,
            orient=tk.VERTICAL,
            command=self.tree.yview,
            style="IDE.Vertical.TScrollbar",
        )
        scrollbar_shown = [False]

        def on_tree_scroll(first, last):
            tree_scrollbar.set(first, last)
            needed = float(first) > 0.0 or float(last) < 1.0
            if needed and not scrollbar_shown[0]:
                tree_scrollbar.pack(side=tk.RIGHT, fill=tk.Y, before=self.tree)
                scrollbar_shown[0] = True
            elif not needed and scrollbar_shown[0]:
                tree_scrollbar.pack_forget()
                scrollbar_shown[0] = False

        self.tree.configure(yscrollcommand=on_tree_scroll)
        self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        self.tree.bind("<<TreeviewOpen>>", self.on_tree_open)
        self.tree.bind("<Double-Button-1>", self.on_tree_double_click)
        self.tree.bind("<Return>", self.on_tree_return)
        self.tree.bind("<F2>", lambda event: self.explorer_rename())
        self.tree.bind("<Delete>", lambda event: self.explorer_delete())
        self.tree_menu = tk.Menu(self.tree, tearoff=False)
        if sys.platform == "darwin":
            self.tree.bind("<BackSpace>", lambda event: self.explorer_delete())
            self.tree.bind("<Button-2>", self.show_tree_menu)
            self.tree.bind("<Control-Button-1>", self.show_tree_menu)
        else:
            self.tree.bind("<Button-3>", self.show_tree_menu)

        self.empty_view = tk.Frame(body, background=panel)
        tk.Label(
            self.empty_view,
            text="No folder is open",
            background=panel,
            foreground=muted,
        ).pack(pady=(32, 10))
        self.empty_folder_button = tk.Button(
            self.empty_view,
            text="Open Folder",
            command=self.open_folder,
            relief=tk.FLAT,
            borderwidth=0,
            padx=12,
            pady=6,
            background="#f0f0f0",
            foreground="#24292f",
            activebackground="#e4e4e4",
            activeforeground="#24292f",
        )
        self.empty_folder_button.pack()
        self.empty_view.pack(fill=tk.BOTH, expand=True)
        self._build_side_panels()
        self.main_split.add(self.sidebar, width=240, minsize=150, stretch="never")

    def toggle_sidebar(self, event=None):
        if self.sidebar_visible:
            self.main_split.forget(self.sidebar)
        else:
            self.main_split.add(
                self.sidebar, before=self.paned, width=240, minsize=150, stretch="never"
            )
        self.sidebar_visible = not self.sidebar_visible
        self._style_activity_bar()
        return "break"

    def _build_activity_bar(self):
        self.activity_bar = tk.Frame(
            self.root, width=self.ACTIVITY_WIDTH, background="#e7e7e7"
        )
        self.activity_bar.pack(side=tk.LEFT, fill=tk.Y)
        self.activity_bar.pack_propagate(False)
        self.activity_buttons = {}
        self.activity_hover = None
        for name, _title in self.SIDE_PANELS:
            canvas = tk.Canvas(
                self.activity_bar,
                width=self.ACTIVITY_WIDTH,
                height=self.ACTIVITY_WIDTH,
                highlightthickness=0,
                borderwidth=0,
                cursor="hand2",
            )
            canvas.pack(side=tk.TOP)
            canvas.bind(
                "<Button-1>", lambda event, n=name: self.show_side_panel(n, toggle=True)
            )
            canvas.bind("<Enter>", lambda event, n=name: self._hover_activity(n))
            canvas.bind("<Leave>", lambda event: self._hover_activity(None))
            self.activity_buttons[name] = canvas
        self._style_activity_bar()

    def _hover_activity(self, name):
        self.activity_hover = name
        self._style_activity_bar()

    def _style_activity_bar(self):
        if not hasattr(self, "activity_bar"):
            return
        dark = self.theme == "dark"
        bar = "#333333" if dark else "#e7e7e7"
        idle = "#858585" if dark else "#6f6f6f"
        hover = "#cccccc" if dark else "#333333"
        active = "#ffffff" if dark else "#1f1f1f"
        accent = "#3794ff" if dark else self.TAB_ACCENT
        self.activity_bar.configure(background=bar)
        size = self.ACTIVITY_WIDTH
        for name, canvas in self.activity_buttons.items():
            selected = self.sidebar_visible and self.side_panel == name
            color = (
                active if selected else hover if self.activity_hover == name else idle
            )
            canvas.configure(background=bar)
            canvas.delete("all")
            if selected:
                canvas.create_rectangle(0, 6, 2, size - 6, fill=accent, outline=accent)
            self._draw_activity_icon(canvas, name, color)

    @staticmethod
    def _draw_activity_icon(canvas, name, color):
        if name == "explorer":
            canvas.create_line(
                14, 10, 24, 10, 30, 16, 30, 34, 14, 34, 14, 10, fill=color, width=2
            )
            canvas.create_line(24, 10, 24, 16, 30, 16, fill=color, width=2)
        elif name == "search":
            canvas.create_oval(13, 11, 28, 26, outline=color, width=2)
            canvas.create_line(26, 25, 33, 32, fill=color, width=2, capstyle="round")
        else:
            canvas.create_line(13, 14, 33, 14, fill=color, width=2)
            canvas.create_line(17, 14, 17, 30, fill=color, width=2)
            canvas.create_line(17, 22, 33, 22, fill=color, width=2)
            canvas.create_line(17, 30, 33, 30, fill=color, width=2)

    def _build_side_panels(self):
        self._make_outline_icons()
        self.side_separators = []
        self._build_search_panel()
        self._build_outline_panel()
        self.side_panels = {
            "explorer": self.explorer_panel,
            "search": self.search_panel,
            "outline": self.outline_panel,
        }
        self.explorer_panel.pack(fill=tk.BOTH, expand=True)
        self.side_panel = "explorer"

    def _make_result_tree(
        self, parent, style="Explorer.Treeview", background="#f3f3f3"
    ):
        holder = tk.Frame(parent, background=background)
        tree = ttk.Treeview(holder, show="tree", selectmode="browse", style=style)
        tree.column("#0", width=100, stretch=True)
        scrollbar = ttk.Scrollbar(
            holder,
            orient=tk.VERTICAL,
            command=tree.yview,
            style="IDE.Vertical.TScrollbar",
        )
        shown = [False]

        def on_scroll(first, last):
            scrollbar.set(first, last)
            needed = float(first) > 0.0 or float(last) < 1.0
            if needed and not shown[0]:
                scrollbar.pack(side=tk.RIGHT, fill=tk.Y, before=tree)
                shown[0] = True
            elif not needed and shown[0]:
                scrollbar.pack_forget()
                shown[0] = False

        tree.configure(yscrollcommand=on_scroll)
        tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        return holder, tree

    def _side_header(self, panel, title, action_text, action):
        header = tk.Frame(panel, background="#f3f3f3")
        header.pack(side=tk.TOP, fill=tk.X, padx=12, pady=(10, 6))
        tk.Label(header, text=title, background="#f3f3f3", foreground="#6f6f6f").pack(
            side=tk.LEFT
        )
        link = tk.Label(
            header,
            text=action_text,
            background="#f3f3f3",
            foreground="#6f6f6f",
            cursor="hand2",
        )
        link.pack(side=tk.RIGHT)
        link.bind("<Button-1>", lambda event: action())
        line = tk.Frame(panel, background="#e0e0e0", height=1)
        line.pack(side=tk.TOP, fill=tk.X)
        self.side_separators.append(line)

    def show_side_panel(self, name, toggle=False, focus=True):
        if name not in self.side_panels:
            return "break"
        if toggle and self.sidebar_visible and self.side_panel == name:
            return self.toggle_sidebar()
        if not self.sidebar_visible:
            self.toggle_sidebar()
        if name != self.side_panel:
            self.side_panels[self.side_panel].pack_forget()
            self.side_panels[name].pack(fill=tk.BOTH, expand=True)
            self.side_panel = name
        if name == "outline":
            self.outline_structure = None
            self.refresh_outline()
        elif name == "explorer" and self.folder is not None:
            self.refresh_tree()
        self._style_activity_bar()
        if focus:
            {
                "explorer": self.tree,
                "search": self.search_entry,
                "outline": self.outline_entry,
            }[name].focus_set()
        return "break"

    def _style_side_panels(self):
        if not hasattr(self, "search_panel"):
            return
        dark = self.theme == "dark"
        panel = "#252526" if dark else "#f3f3f3"
        text = "#d4d4d4" if dark else "#333333"
        muted = "#a0a0a0" if dark else "#6f6f6f"
        field = "#3c3c3c" if dark else "#ffffff"
        border = "#555555" if dark else "#c8c8c8"
        line = "#3e3e42" if dark else "#e0e0e0"
        accent = "#3794ff" if dark else "#005fb8"
        separators = {str(widget) for widget in self.side_separators}

        def walk(widget):
            if isinstance(widget, tk.Entry):
                widget.configure(
                    background=field,
                    foreground=text,
                    insertbackground=text,
                    highlightbackground=border,
                    highlightcolor=accent,
                    disabledbackground=field,
                    selectbackground="#264f78" if dark else "#cce5ff",
                    selectforeground="#ffffff" if dark else "#172b4d",
                )
            elif isinstance(widget, tk.Label):
                widget.configure(background=panel, foreground=muted)
            elif isinstance(widget, tk.Frame):
                widget.configure(
                    background=line if str(widget) in separators else panel
                )
            for child in widget.winfo_children():
                walk(child)

        for container in (self.search_panel, self.outline_panel):
            walk(container)
        self._refresh_search_toggles()
        self._set_search_status(*self.search_status_state)
