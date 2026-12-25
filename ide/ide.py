"""The desktop IDE of CuffScript. This file starts it; what it is made of is in the package `cuffide` beside it."""

import os
import sys
import tkinter as tk
import traceback
from pathlib import Path
from tkinter import messagebox

from cuffide.app import CuffScriptIDE

MINIMUM_PYTHON_VERSION = (3, 8)


def main():
    # A windowed (console=False) build has no stdout/stderr; code that writes to them must not crash.
    for stream_name in ("stdout", "stderr"):
        if getattr(sys, stream_name) is None:
            setattr(sys, stream_name, open(os.devnull, "w", encoding="utf-8"))
    if sys.version_info[:2] < MINIMUM_PYTHON_VERSION:
        current_version = ".".join(str(part) for part in sys.version_info[:3])
        message = (
            "CuffScript IDE requires Python 3.8 or later.\n"
            f"Current version: Python {current_version}\n"
            "Update Python and try again."
        )
        try:
            import ctypes

            if os.name == "nt":
                ctypes.windll.user32.MessageBoxW(0, message, "CuffScript IDE", 0x10)
            else:
                sys.stderr.write(message + "\n")
        except Exception:
            sys.stderr.write(message + "\n")
        return 1
    if os.name == "nt":
        # Without this, Windows scales the whole window as a bitmap on high-DPI screens: blurry text, clipped labels.
        try:
            import ctypes

            try:
                ctypes.windll.shcore.SetProcessDpiAwareness(1)
            except (AttributeError, OSError):
                ctypes.windll.user32.SetProcessDPIAware()
        except Exception:
            pass
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        message = (
            "Could not start the Tkinter interface. Make sure Tcl/Tk is installed. "
            "On Linux, verify that a graphical session (DISPLAY or WAYLAND_DISPLAY) is available.\n\n"
            f"Details: {exc}"
        )
        try:
            import ctypes

            if os.name == "nt":
                ctypes.windll.user32.MessageBoxW(0, message, "CuffScript IDE", 0x10)
            else:
                sys.stderr.write(message + "\n")
        except Exception:
            sys.stderr.write(message + "\n")
        return 1
    holder = {"app": None, "shown": False}

    def report_error(exc_type, exc_value, exc_tb):
        # A bug in one callback should not take the whole editor (and unsaved tabs) down.
        details = "".join(traceback.format_exception(exc_type, exc_value, exc_tb))
        try:
            sys.stderr.write(details)
        except Exception:
            pass
        app = holder["app"]
        try:
            if app is not None:
                app.status_var.set(f"Internal error: {exc_value}")
            if not holder["shown"]:
                holder["shown"] = True
                messagebox.showerror(
                    "Internal Error",
                    "Something went wrong, but the IDE is still running.\n"
                    "Consider saving your work and restarting.\n\n"
                    f"{exc_type.__name__}: {exc_value}",
                    parent=root,
                )
        except Exception:
            pass

    root.report_callback_exception = report_error
    try:
        app = CuffScriptIDE(root)
        holder["app"] = app
        # Files named on the command line, as when a .cuff file is opened from Explorer.
        for argument in sys.argv[1:]:
            app.load_file(Path(argument))
        root.mainloop()
    except Exception as exc:
        try:
            messagebox.showerror(
                "IDE Error",
                f"An error occurred while starting or running the IDE.\n{exc}",
                parent=root,
            )
        except tk.TclError:
            sys.stderr.write(f"CuffScript IDE error: {exc}\n")
        try:
            root.destroy()
        except tk.TclError:
            pass
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
