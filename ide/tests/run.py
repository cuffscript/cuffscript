#!/usr/bin/env python3
"""Drives the IDE's own window class for the faults that only show in a running IDE: a save that fails half way, a
program that prints without end, a window closed while a program runs, a link to a folder that is deleted, and how the
window is divided. It also checks where a comment ends.

    python ide/tests/run.py

Python stands in for cuffc as the program the IDE starts, so nothing has to be built. It needs a display (on a server,
run it under xvfb-run). Exit status 0 when everything passed.
"""

import errno
import os
import shutil
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import tkinter as tk

import ide

LIMIT = 40  # seconds for the whole test
failures = 0


def check(condition, what):
    global failures
    print(("ok    " if condition else "FAIL  ") + what, flush=True)
    failures += not condition


def saving(folder):
    write = ide.CuffScriptIDE._write_file
    script = folder / "keep.cuff"
    script.write_bytes(b"one\n")
    write(script, "two\nthree\n", "\r\n", True)
    check(script.read_bytes() == b"\xef\xbb\xbftwo\r\nthree\r\n", "a save keeps the line endings and the byte order mark")

    def full_disk(_descriptor):
        raise OSError(errno.ENOSPC, "No space left on device")

    fsync, os.fsync = os.fsync, full_disk
    try:
        write(script, "four", "\n", False)
        check(False, "a save on a full disk is reported")
    except OSError as exc:
        check(exc.errno == errno.ENOSPC, "a save on a full disk is reported")
    finally:
        os.fsync = fsync
    check(script.read_bytes() == b"\xef\xbb\xbftwo\r\nthree\r\n", "and leaves the script as it was")

    def locked(_source, _target):
        raise PermissionError(errno.EACCES, "locked")

    replace, os.replace = os.replace, locked
    try:
        write(script, "five", "\n", False)
    finally:
        os.replace = replace
    check(script.read_bytes() == b"five", "a script that cannot be replaced is written in place")
    check([item.name for item in folder.iterdir()] == ["keep.cuff"], "no temporary file is left")


def deleting(folder):
    outside = folder / "outside"
    outside.mkdir()
    (outside / "kept.cuff").write_bytes(b"kept")
    link = folder / "link"
    if os.name == "nt":
        import _winapi

        _winapi.CreateJunction(str(outside), str(link))
    else:
        link.symlink_to(outside, target_is_directory=True)
    filled = folder / "filled"
    filled.mkdir()
    script = filled / "read_only.cuff"
    script.write_bytes(b"one")
    script.chmod(0o444)
    app = ide.CuffScriptIDE.__new__(ide.CuffScriptIDE)

    check(app._is_link(link) and not app._is_link(outside), "a link to a folder is told from a folder")
    app._delete_path(link)
    check(not os.path.lexists(link), "deleting a link to a folder removes the link")
    check((outside / "kept.cuff").read_bytes() == b"kept", "and leaves the folder it leads to")
    app._delete_path(filled)
    check(not filled.exists(), "deleting a folder removes a read-only file in it")

    def refused(path, *_args, **_kwargs):
        raise PermissionError(errno.EACCES, "Permission denied", str(path))

    scandir, os.scandir = os.scandir, refused
    try:
        app._delete_path(outside)
        check(False, "a folder that cannot be read is reported")
    except OSError as exc:
        check(exc.errno == errno.EACCES, "a folder that cannot be read is reported")
    finally:
        os.scandir = scandir


def highlighting(_folder):
    app = ide.CuffScriptIDE.__new__(ide.CuffScriptIDE)

    def comments(source):
        return [source[a:b] for a, b, tag in app._scan_highlights(source) if tag == "comment"]

    check(comments("  note:\na\nendnote print(1)\nprint(2)\n") == ["note:\na\nendnote print(1)"],
          "the line that ends a comment on lines of its own is all comment")
    check(comments("x = 1 note:\na\nendnote + 5\nprint(2)\n") == ["note:\na\nendnote"],
          "after a comment that began behind code the statement goes on")
    check(comments("note:\nendnotes legendnote my_endnote\nendnote\nprint(2)\n") == ["note:\nendnotes legendnote my_endnote\nendnote"],
          "only the word itself ends a comment")


def layout(_folder):
    root = tk.Tk()
    app = ide.CuffScriptIDE(root)
    check(getattr(app, "app_icon", None), "run from the repository, the window has the program's icon")

    def heights():
        for _ in range(40):
            root.update()
            time.sleep(0.01)
        return [root.nametowidget(str(pane)).winfo_height() for pane in app.paned.panes()]

    editor, terminal = heights()
    check(editor > terminal >= 200, f"the editor starts with more room than the terminal ({editor} and {terminal})")
    root.geometry("1080x680")
    shorter, same = heights()
    check(shorter < editor and same == terminal, f"a change of the window's height goes to the editor ({shorter} and {same})")
    app.close_window()


def running(folder):
    root = tk.Tk()
    root.withdraw()
    app = ide.CuffScriptIDE(root)
    app.confirm_close = lambda _doc: True
    app.engine_path = Path(sys.executable)
    app.set_folder(folder)

    def turn(seconds, until=lambda: False):
        """Runs the window for a time; gives the longest it went without answering."""
        worst, last = 0, time.monotonic()
        end = last + seconds
        while time.monotonic() < end and not until():
            root.update()
            now = time.monotonic()
            worst, last = max(worst, now - last), now
            time.sleep(0.001)
        return worst

    def run(source):
        app.editor.delete("1.0", "end")
        app.editor.insert("1.0", source)
        app.start_run()

    turn(0.5)
    run("import sys\nfor i in range(100000):\n    print('line', i)\nprint('last', file=sys.stderr)\n")
    turn(20, until=lambda: not app.running)
    shown = app.output.get("1.0", "end-1c")
    check(not app.running and "line 99999\n" in shown and "last\n" in shown, "all that a program prints before it ends is shown")

    run("while True:\n    print('x' * 60)\n")
    worst = turn(3)
    check(app.running and worst < 1, f"a program that prints without end leaves the window answering (longest wait {worst:.2f} s)")
    app.stop_code()
    turn(5, until=lambda: not app.running)
    check(not app.running, "and Stop ends it")

    run("while True:\n    print('x' * 60)\n")
    turn(1)
    app.close_window()
    left = [item.name for item in folder.iterdir() if item.name.startswith(".cuffscript_ide_")]
    check(not left, "closing the window while a program runs leaves no temporary file")


def main():
    # The fault this looks for is a window that never answers again, so nothing in the main thread could report it.
    def give_up():
        print("FAIL  the IDE stopped answering", flush=True)
        os._exit(1)

    timer = threading.Timer(LIMIT, give_up)
    timer.daemon = True
    timer.start()
    for test in (saving, deleting, highlighting, layout, running):
        folder = Path(tempfile.mkdtemp(prefix="cuffscript_ide_test_"))
        test(folder)
        for _ in range(20):  # a program that was stopped a moment ago may still hold its folder on Windows
            shutil.rmtree(folder, ignore_errors=True)
            if not folder.exists():
                break
            time.sleep(0.1)
        check(not folder.exists(), "the folder of the test is gone")
    print("failed: %d" % failures if failures else "all passed", flush=True)
    os._exit(1 if failures else 0)


if __name__ == "__main__":
    main()
