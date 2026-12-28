"""Finding cuffc and cufffmt, and what the cuffc in use can do."""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from tkinter import filedialog


class EngineMixin:
    FALLBACK_FLAGS = {
        "--ast": False,
        "--check": False,
        "--bytecode": False,
        "--root": True,
        "--max-steps": True,
        "--timeout": True,
        "--no-check": False,
        "--no-network": False,
        "--allow-private-network": False,
        "--no-filesystem": False,
        "--allow-read": True,
        "--allow-write": True,
        "--hardware": False,
        "--help": False,
    }

    def _init_engine(self):
        self.engine_path = self.find_engine()
        self.formatter_path = self.find_formatter()
        self.flag_cache_key = None
        self.flag_info = {}
        self.engine_help_text = ""

    def find_engine(self):
        configured = os.environ.get("CUFFC_PATH")
        if configured:
            path = Path(configured).expanduser()
            if path.is_file():
                return path.resolve()
        names = ("cuffc.exe", "cuffc") if os.name == "nt" else ("cuffc", "cuffc.exe")
        search_dirs = [self.base_dir, Path.cwd()]
        if getattr(sys, "frozen", False):
            # Packaged app: base_dir is PyInstaller's temp folder, so also look next to the
            # executable (and next to the .app bundle on macOS).
            exe_dir = Path(sys.executable).resolve().parent
            search_dirs.insert(0, exe_dir)
            if sys.platform == "darwin" and exe_dir.parent.name == "Contents":
                search_dirs.insert(1, exe_dir.parents[2])
        for directory in search_dirs:
            for name in names:
                candidate = directory / name
                if candidate.is_file():
                    return candidate.resolve()
        for name in names:
            located = shutil.which(name)
            if located:
                return Path(located).resolve()
        return self.base_dir / names[0]

    def find_formatter(self):
        """cufffmt: CUFFFMT_PATH, then beside the compiler, beside the IDE, in the repository's formatter/, on PATH."""
        configured = os.environ.get("CUFFFMT_PATH")
        if configured:
            path = Path(configured).expanduser()
            if path.is_file():
                return path.resolve()
        names = ("cufffmt.exe", "cufffmt") if os.name == "nt" else ("cufffmt", "cufffmt.exe")
        search_dirs = []
        if self.engine_path:
            search_dirs.append(Path(self.engine_path).parent)
        if getattr(sys, "frozen", False):
            search_dirs.append(Path(sys.executable).resolve().parent)
        search_dirs += [self.base_dir, self.base_dir.parent / "formatter", Path.cwd()]
        for directory in search_dirs:
            for name in names:
                candidate = directory / name
                if candidate.is_file():
                    return candidate.resolve()
        for name in names:
            located = shutil.which(name)
            if located:
                return Path(located).resolve()
        return None

    def update_engine_status(self):
        if (
            self.engine_path
            and self.engine_path.is_file()
            and (os.name == "nt" or os.access(self.engine_path, os.X_OK))
        ):
            self.engine_var.set(f"Compiler: {self.engine_path.name}")
        else:
            self.engine_var.set("Compiler: Not found")
        self.recheck_problems()

    def choose_engine(self):
        file_path = filedialog.askopenfilename(
            parent=self.root,
            title="Select CuffScript Compiler",
            filetypes=(
                [("Executable", "*.exe"), ("All files", "*")]
                if os.name == "nt"
                else [("All files", "*")]
            ),
        )
        if file_path:
            chosen = Path(file_path).resolve()

            def apply():
                self.engine_path = chosen
                self.update_engine_status()

            if self.running:
                apply()
            else:
                self._issue_command(f"%ENGINE {self._quote_argument(str(chosen))}")

    def _load_engine_flags(self):
        try:
            key = (str(self.engine_path), self.engine_path.stat().st_mtime)
        except OSError:
            key = (str(self.engine_path), None)
        if key == self.flag_cache_key:
            return
        self.flag_cache_key = key
        self.flag_info = {}
        self.engine_help_text = ""
        options = {
            "stdin": subprocess.DEVNULL,
            "stdout": subprocess.PIPE,
            "stderr": subprocess.STDOUT,
        }
        if os.name == "nt":
            options["creationflags"] = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        try:
            result = subprocess.run(
                [str(self.engine_path), "--help"], timeout=3, **options
            )
            self.engine_help_text = result.stdout.decode("utf-8", "replace").replace(
                "\r\n", "\n"
            )
        except (OSError, subprocess.SubprocessError, ValueError):
            return
        for line in self.engine_help_text.split("\n"):
            if not re.match(r"\s+-", line):
                continue
            head = re.split(r"\s{2,}", line.strip(), maxsplit=1)[0]
            for part in head.split(","):
                words = part.strip().split()
                if words and words[0].startswith("-"):
                    self.flag_info[words[0]] = any("<" in word for word in words[1:])

    def _known_flags(self):
        self._load_engine_flags()
        return self.flag_info or self.FALLBACK_FLAGS
