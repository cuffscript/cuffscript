"""Help > About."""

import sys
import webbrowser
import tkinter as tk
from tkinter import ttk
from tkinter import font as tkfont


class AboutMixin:
    ABOUT_LINKS = (
        ("GitHub", "https://github.com/cuffscript/cuffscript/"),
        ("Website", "https://cuffscript.pages.dev/"),
    )

    def open_link(self, url):
        try:
            opened = webbrowser.open(url)
        except Exception:
            opened = False
        if not opened:
            # No browser available: put the address on the clipboard instead.
            try:
                self.root.clipboard_clear()
                self.root.clipboard_append(url)
                self.status_var.set(f"Could not open a browser; copied {url}")
            except tk.TclError:
                pass

    def show_about(self):
        existing = getattr(self, "about_dialog", None)
        try:
            if existing is not None and existing.winfo_exists():
                existing.lift()
                existing.focus_set()
                return
        except tk.TclError:
            pass
        try:
            tk_version = self.root.tk.call("info", "patchlevel")
        except tk.TclError:
            tk_version = "Unavailable"
        python_version = ".".join(str(part) for part in sys.version_info[:3])
        dark = self.theme == "dark"
        background = "#252526" if dark else "#ffffff"
        foreground = "#f1f1f1" if dark else "#24292f"
        muted = "#a0a0a0" if dark else "#6f6f6f"
        dialog = tk.Toplevel(self.root)
        dialog.title("About CuffScript IDE")
        dialog.transient(self.root)
        dialog.resizable(False, False)
        dialog.configure(background=background)
        content = tk.Frame(dialog, background=background, padx=24, pady=20)
        content.pack(fill=tk.BOTH, expand=True)
        heading = tk.Frame(content, background=background)
        heading.pack(fill=tk.X)
        titles = tk.Frame(heading, background=background)
        titles.pack(side=tk.LEFT, fill=tk.X, expand=True)
        tk.Label(
            titles,
            text=f"CuffScript IDE {self.version}".rstrip(),
            font=(self.font_family, 16, "bold"),
            background=background,
            foreground=foreground,
        ).pack(anchor="w")
        tk.Label(
            titles,
            text="A lightweight editor for CuffScript",
            background=background,
            foreground=muted,
        ).pack(anchor="w", pady=(3, 0))
        tk.Frame(content, height=1, background="#3e3e42" if dark else "#e5e5e5").pack(
            fill=tk.X, pady=16
        )
        tk.Label(
            content,
            text=f"Python {python_version}    Tcl/Tk {tk_version}\nRequires Python 3.8 or later",
            justify=tk.LEFT,
            background=background,
            foreground=muted,
        ).pack(anchor="w")
        link_color = "#4daafc" if dark else "#0969da"
        for label, url in self.ABOUT_LINKS:
            row = tk.Frame(content, background=background)
            row.pack(anchor="w", pady=(10, 0))
            tk.Label(
                row,
                text=f"{label}:",
                width=8,
                anchor="w",
                background=background,
                foreground=muted,
            ).pack(side=tk.LEFT)
            link = tk.Label(
                row,
                text=url,
                cursor="hand2",
                background=background,
                foreground=link_color,
                font=tkfont.Font(
                    family=self.font_family,
                    size=max(9, self.font_size - 2),
                    underline=True,
                ),
            )
            link.pack(side=tk.LEFT)
            link.bind("<Button-1>", lambda event, u=url: self.open_link(u))
        ttk.Button(content, text="Close", command=dialog.destroy).pack(
            anchor="e", pady=(16, 0)
        )
        dialog.update_idletasks()
        dialog.geometry(
            f"{max(420, dialog.winfo_reqwidth())}x{dialog.winfo_reqheight()}"
        )
        self.about_dialog = dialog
        dialog.bind("<Escape>", lambda event: dialog.destroy())
        dialog.bind("<Return>", lambda event: dialog.destroy())
        dialog.grab_set()
        dialog.focus_set()
