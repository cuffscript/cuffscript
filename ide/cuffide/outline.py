"""The Outline: the classes, functions and variables of the file."""

import tkinter as tk

from .language import scan_highlights
from .program import outline_symbols, symbol_at


class OutlineMixin:
    def _init_outline(self):
        self.outline_symbols = []
        self.outline_structure = None
        self.outline_items = {}
        self.outline_item_of = {}
        self.outline_stale = True

    def _make_outline_icons(self):
        def draw(shapes):
            image = tk.PhotoImage(master=self.root, width=16, height=16)
            for color, x1, y1, x2, y2 in shapes:
                image.put(color, to=(x1, y1, x2, y2))
            return image

        def frame(color, x1, y1, x2, y2):
            return [
                (color, x1, y1, x2, y1 + 1),
                (color, x1, y2 - 1, x2, y2),
                (color, x1, y1, x1 + 1, y2),
                (color, x2 - 1, y1, x2, y2),
            ]

        diamond = lambda color: [
            (color, 8 - half, row, 8 + half, row + 1)
            for row, half in zip(range(2, 14), (1, 2, 3, 4, 5, 6, 6, 5, 4, 3, 2, 1))
        ]
        self.outline_icons = {
            "class": draw(frame("#d18616", 2, 2, 14, 14) + [("#f1c27a", 4, 4, 12, 12)]),
            "function": draw(diamond("#8a4fd3")),
            "method": draw(diamond("#b07cf0")),
            "constant": draw(
                [
                    ("#2e86de", 4, 5, 12, 11),
                    ("#2e86de", 5, 4, 11, 12),
                    ("#2e86de", 6, 3, 10, 13),
                ]
            ),
            "variable": draw(frame("#1fa2b4", 3, 3, 13, 13)),
            "field": draw(frame("#3fb27f", 3, 3, 13, 13) + [("#3fb27f", 6, 6, 10, 10)]),
        }

    def _build_outline_panel(self):
        panel = tk.Frame(self.sidebar, background="#f3f3f3")
        self.outline_panel = panel
        self._side_header(panel, "Outline", "Collapse", self.collapse_outline)
        form = tk.Frame(panel, background="#f3f3f3")
        form.pack(side=tk.TOP, fill=tk.X, padx=10, pady=(8, 2))
        self.outline_filter = tk.StringVar()
        self.outline_entry = tk.Entry(
            form,
            width=1,
            textvariable=self.outline_filter,
            relief=tk.FLAT,
            borderwidth=0,
            highlightthickness=1,
        )
        self.outline_entry.pack(side=tk.TOP, fill=tk.X, ipady=3)
        self.outline_status = tk.Label(panel, text="", anchor="w")
        self.outline_status.pack(side=tk.TOP, fill=tk.X, padx=12, pady=(6, 4))
        holder, self.outline_tree = self._make_result_tree(panel)
        holder.pack(side=tk.TOP, fill=tk.BOTH, expand=True)
        self.outline_tree.bind("<ButtonRelease-1>", self.on_outline_click)
        self.outline_tree.bind("<Return>", self.on_outline_return)
        self.outline_entry.bind("<Return>", self.outline_first_match)
        self.outline_entry.bind("<Down>", self.focus_outline_tree)
        self.outline_entry.bind("<Escape>", self.escape_outline_filter)
        self.outline_filter.trace_add("write", lambda *args: self.refilter_outline())
        self.outline_keys = {}
        self.outline_open = {}

    def show_outline(self, event=None):
        return self.show_side_panel("outline")

    def collapse_outline(self):
        for item in self.outline_tree.get_children():
            self.outline_tree.item(item, open=False)

    def _outline_visible(self):
        return bool(
            getattr(self, "sidebar_visible", False)
            and getattr(self, "side_panel", None) == "outline"
        )

    def update_outline(self, source, spans):
        """Called after each syntax pass; the panel is only rebuilt while it is showing."""
        if not self._outline_visible():
            self.outline_stale = True
            return
        if source is None:
            self._load_outline([], note="Outline is off for very large files")
            return
        self._load_outline(outline_symbols(source, spans))

    def refresh_outline(self):
        source = self.editor.get("1.0", "end-1c")
        if len(source) > self.LARGE_FILE_CHARS:
            self._load_outline([], note="Outline is off for very large files")
            return
        self._load_outline(outline_symbols(source, scan_highlights(source)))

    def refilter_outline(self):
        self._load_outline(self.outline_symbols)

    def _load_outline(self, symbols, note=None):
        self.outline_stale = False
        self.outline_note = note
        structure = (
            tuple((s["kind"], s["name"], s["detail"], s["parent"]) for s in symbols),
            self.outline_filter.get(),
            note,
        )
        self.outline_symbols = symbols
        if structure != self.outline_structure:
            self.outline_structure = structure
            self._rebuild_outline_tree()
        self.sync_outline_cursor()

    @staticmethod
    def _outline_label(symbol):
        if symbol["kind"] in ("function", "method"):
            text = symbol["name"] + symbol["detail"]
            return text if len(text) <= 60 else text[:59] + "…"
        if symbol["kind"] == "class":
            return symbol["name"] + (
                f"  {symbol['detail']}" if symbol["detail"] else ""
            )
        text = f"{symbol['name']} : {symbol['detail']}"
        return text + ("  (private)" if symbol["private"] else "")

    def _rebuild_outline_tree(self):
        tree = self.outline_tree
        for item, key in self.outline_keys.items():
            if tree.exists(item) and tree.get_children(item):
                self.outline_open[key] = bool(tree.item(item, "open"))
        first = tree.yview()[0]
        tree.delete(*tree.get_children())
        self.outline_items, self.outline_item_of, self.outline_keys = {}, {}, {}
        symbols = self.outline_symbols
        needle = self.outline_filter.get().strip().casefold()
        if needle:
            visible = set()
            for index, symbol in enumerate(symbols):
                if needle in symbol["name"].casefold():
                    walk = index
                    while walk is not None and walk not in visible:
                        visible.add(walk)
                        walk = symbols[walk]["parent"]
            for index, symbol in enumerate(symbols):
                parent = symbol["parent"]
                if (
                    parent is not None
                    and parent in visible
                    and needle in symbols[parent]["name"].casefold()
                ):
                    visible.add(index)
        else:
            visible = set(range(len(symbols)))
        created = {}
        for index, symbol in enumerate(symbols):
            if index not in visible:
                continue
            key = (symbol["kind"], symbol["name"])
            parent_item = created.get(symbol["parent"], "")
            item = tree.insert(
                parent_item,
                "end",
                text=self._outline_label(symbol),
                image=self.outline_icons[symbol["kind"]],
                open=True if needle else self.outline_open.get(key, True),
            )
            created[index] = item
            self.outline_items[item] = index
            self.outline_item_of[index] = item
            self.outline_keys[item] = key
        if not symbols:
            self.outline_status.configure(
                text=getattr(self, "outline_note", None) or "No symbols in this file"
            )
        elif not visible:
            self.outline_status.configure(text="No matching symbols")
        else:
            count = len(symbols)
            self.outline_status.configure(
                text=f"{count} symbol{'s' if count != 1 else ''}"
            )
        tree.yview_moveto(first)

    def sync_outline_cursor(self):
        """Highlight the symbol that holds the cursor."""
        if not self._outline_visible() or not self.outline_symbols:
            return
        try:
            line = int(self.editor.index(tk.INSERT).split(".")[0])
        except tk.TclError:
            return
        item = self.outline_item_of.get(symbol_at(self.outline_symbols, line))
        tree = self.outline_tree
        if item is not None and tree.exists(item):
            if tree.selection() != (item,):
                tree.selection_set(item)
                tree.see(item)
        elif tree.selection():
            tree.selection_remove(tree.selection())

    def go_to_symbol(self, index):
        if index is None or index >= len(self.outline_symbols):
            return
        symbol = self.outline_symbols[index]
        self._select_range(symbol["line"], symbol["col"], len(symbol["name"]))

    def on_outline_click(self, event):
        item = self.outline_tree.identify_row(event.y)
        if not item:
            return
        if "indicator" in str(self.outline_tree.identify("element", event.x, event.y)):
            return
        self.outline_tree.selection_set(item)
        self.go_to_symbol(self.outline_items.get(item))

    def on_outline_return(self, event=None):
        selection = self.outline_tree.selection()
        if selection:
            self.go_to_symbol(self.outline_items.get(selection[0]))
        return "break"

    def outline_first_match(self, event=None):
        children = self.outline_tree.get_children()
        if children:
            self.go_to_symbol(self.outline_items.get(children[0]))
        return "break"

    def focus_outline_tree(self, event=None):
        children = self.outline_tree.get_children()
        if children:
            self.outline_tree.focus_set()
            self.outline_tree.selection_set(children[0])
            self.outline_tree.focus(children[0])
        return "break"

    def escape_outline_filter(self, event=None):
        if self.outline_filter.get():
            self.outline_filter.set("")
        else:
            self.editor.focus_set()
        return "break"
