"""The window: what it is made of, and how it starts and ends."""

import re
import subprocess
import sys
import tkinter as tk
from pathlib import Path
from tkinter import ttk

from .about import AboutMixin
from .commands import CommandsMixin
from .completion import CompletionMixin
from .documents import DocumentsMixin
from .editing import EditingMixin
from .editor import EditorMixin
from .engine import EngineMixin
from .error_links import ErrorLinksMixin
from .explorer import ExplorerMixin
from .find import FindMixin
from .hints import HintMixin
from .menus import MenuMixin
from .outline import OutlineMixin
from .problem_list import ProblemListMixin
from .problems import ProblemsMixin
from .runner import RunnerMixin
from .search import SearchMixin
from .sidebar import SidebarMixin
from .terminal import TerminalMixin
from .theme import ThemeMixin
from .typing_helpers import TypingMixin
from .window import WindowMixin


def _active(name):
    def getter(self):
        return getattr(self.doc, name)

    def setter(self, value):
        setattr(self.doc, name, value)

    return property(getter, setter)


class CuffScriptIDE(
    WindowMixin,
    EngineMixin,
    MenuMixin,
    ThemeMixin,
    SidebarMixin,
    ExplorerMixin,
    SearchMixin,
    OutlineMixin,
    ProblemsMixin,
    ProblemListMixin,
    DocumentsMixin,
    EditorMixin,
    TypingMixin,
    EditingMixin,
    FindMixin,
    CompletionMixin,
    HintMixin,
    RunnerMixin,
    TerminalMixin,
    CommandsMixin,
    ErrorLinksMixin,
    AboutMixin,
):
    # What the parts ask of the open file is asked of the one in front.
    editor = _active("editor")
    line_numbers = _active("line_numbers")
    vertical_scrollbar = _active("vertical_scrollbar")
    horizontal_scrollbar = _active("horizontal_scrollbar")
    current_file_path = _active("path")
    dirty = _active("dirty")
    line_ending = _active("line_ending")
    numbered_lines = _active("numbered_lines")

    def __init__(self, root):
        self.root = root
        self.base_dir = Path(__file__).resolve().parent.parent  # the folder of ide.py, or the one it is unpacked to
        self.version = self.read_version()
        self._init_window()
        self._init_engine()
        self._init_theme()
        self._init_sidebar()
        self._init_explorer()
        self._init_search()
        self._init_outline()
        self._init_problems()
        self._init_problem_list()
        self._init_documents()
        self._init_editor()
        self._init_find()
        self._init_hints()
        self._init_runner()
        self._init_terminal()
        self._init_commands()
        self.app_icon = None
        self.closing = False
        self.root.title("CuffScript IDE - Untitled")
        self.root.geometry("1080x780")
        self.root.minsize(760, 520)
        self._set_window_icon()
        self.root.protocol("WM_DELETE_WINDOW", self.close_window)
        if sys.platform == "darwin":
            self.root.createcommand("tk::mac::Quit", self.close_window)
        try:
            ttk.Style(self.root).theme_use("clam")
        except tk.TclError:
            pass
        self._build_menu()
        self._build_status_bar()
        self._build_workspace()
        self._build_editor_area()
        self._build_output_area()
        self._bind_events()
        self.update_status()
        self.update_engine_status()
        self.apply_theme(self.theme)
        self._prepare_command_input()

    def read_version(self):
        """The version in VERSION.txt (6.11.0): packed beside the program, or at the repository's root."""
        for path in (self.base_dir / "VERSION.txt", self.base_dir.parent / "VERSION.txt"):
            try:
                text = path.read_text(encoding="utf-8").strip()
            except OSError:
                continue
            if re.fullmatch(r"\d+\.\d+\.\d+", text):
                return text
        return ""

    def _set_window_icon(self):
        """The program's icon: packed beside the program, or in the repository's assets/."""
        self.app_icon = None
        for folder in (self.base_dir, self.base_dir.parent):
            icon_path = folder / "assets" / "cuffscript_symbol_512.png"
            try:
                self.app_icon = tk.PhotoImage(master=self.root, file=str(icon_path))
                self.root.iconphoto(True, self.app_icon)
                return
            except (OSError, tk.TclError):
                continue

    def _build_workspace(self):
        self.main_split = tk.PanedWindow(
            self.root,
            orient=tk.HORIZONTAL,
            sashwidth=4,
            sashrelief=tk.FLAT,
            background="#d8d8d8",
            borderwidth=0,
        )
        self._build_activity_bar()
        self.main_split.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        self._build_sidebar()

    def _build_status_bar(self):
        status_frame = ttk.Frame(self.root, padding=(10, 5))
        status_frame.pack(side=tk.BOTTOM, fill=tk.X)
        self.status_var = tk.StringVar(value="Ready")
        self.position_var = tk.StringVar(value="Ln 1, Col 1")
        self.engine_var = tk.StringVar(value="Checking compiler")
        ttk.Label(status_frame, textvariable=self.status_var, anchor="w").pack(
            side=tk.LEFT, fill=tk.X, expand=True
        )
        ttk.Label(status_frame, textvariable=self.engine_var, anchor="e").pack(
            side=tk.RIGHT, padx=(8, 12)
        )
        ttk.Label(status_frame, textvariable=self.position_var, anchor="e").pack(
            side=tk.RIGHT
        )

    def update_status(self, event=None):
        if not hasattr(self, "editor"):
            return
        line = self.editor.index(tk.INSERT).split(".")[0]
        column = len(self.editor.get("insert linestart", tk.INSERT))  # characters, as the engine counts them
        self.position_var.set(f"Ln {line}, Col {column + 1}")
        if self.running:
            self.status_var.set("Running")

    def update_title(self):
        doc = self.doc
        dirty = "* " if doc.dirty else ""
        self.root.title(f"{dirty}CuffScript IDE - {self._display_name(doc)}")
        self._refresh_tab(doc)
        self._refresh_problems_ui()

    def close_window(self):
        if self.closing:
            return
        for doc in list(self.docs):
            if not self.confirm_close(doc):
                return
        if self.running:
            self.closing = True
            if self.stop_event is not None:
                self.stop_event.set()
            if self.process is not None:
                self._terminate_process_tree(self.process)
                if self.process.poll() is None:
                    try:
                        self.process.wait(timeout=0.5)
                    except (OSError, subprocess.TimeoutExpired):
                        self._terminate_process_tree(self.process, force=True)
            if self.temp_path is not None:
                try:
                    self.temp_path.unlink(missing_ok=True)
                except OSError:
                    pass
        for job in (
            self.highlight_job, self.poll_job, self.search_job, self.search_poll_job, self.problem_job,
            self.problem_poll_job, self.problem_tip_job, self.find_job, self.keyboard_job, self.tree_job,
        ):
            if job is not None:
                try:
                    self.root.after_cancel(job)
                except tk.TclError:
                    pass
        self.search_job = self.search_poll_job = None
        if self.search_cancel is not None:
            self.search_cancel.set()
        self.root.destroy()
