"""The window as a whole on Windows: its picture when it comes back from the taskbar, and the keyboard."""

import ctypes
import sys
import time
import tkinter as tk

if sys.platform == "win32":
    from ctypes import wintypes

    class ThreadInfo(ctypes.Structure):  # GUITHREADINFO
        _fields_ = (
            [("size", wintypes.DWORD), ("flags", wintypes.DWORD)]
            + [(name, wintypes.HWND) for name in ("active", "focus", "capture", "menu", "moving", "caret")]
            + [("caret_place", wintypes.RECT)]
        )

    QS_PAINT = 0x20


class WindowMixin:
    DRAWING_LIMIT = 0.5  # seconds after which the window is shown, drawn or not
    KEYBOARD_DELAY = 700

    def _init_window(self):
        self.window_veiled = False
        self.keyboard_job = None
        if sys.platform != "win32":
            return
        self.root.bind("<Unmap>", self.on_window_unmap, add="+")
        self.root.bind("<Map>", self.on_window_map, add="+")
        self.root.bind("<Button>", lambda event: self.root.after_idle(self.keep_keyboard), add="+")
        self._watch_keyboard()

    # Windows throws the picture of a minimised window away, and shows a black one until every widget has drawn itself again.
    # So the window comes back invisible, and is shown when it is drawn.

    def on_window_unmap(self, event):
        if event.widget is self.root and self.root.state() == "iconic":
            self.window_veiled = True
            self.root.attributes("-alpha", 0.0)

    def on_window_map(self, event):
        if event.widget is self.root and self.window_veiled:
            self.unveil_window(time.monotonic() + self.DRAWING_LIMIT)

    def unveil_window(self, deadline):
        if not self.window_veiled or self.root.state() == "iconic":
            return
        waiting = ctypes.windll.user32.GetQueueStatus(QS_PAINT) >> 16
        if waiting and time.monotonic() < deadline:
            self.root.after(2, self.unveil_window, deadline)
            return
        self.root.update_idletasks()  # a widget draws when nothing else is left to do
        self.window_veiled = False
        self.root.attributes("-alpha", 1.0)

    # A window that is brought back without being activated, as by showing the desktop twice, can be the active one while the
    # keyboard is nowhere. Tk then gives no widget the cursor, whatever is clicked, until the window is activated again.

    def _watch_keyboard(self):
        self.keep_keyboard()
        self.keyboard_job = self.root.after(self.KEYBOARD_DELAY, self._watch_keyboard)

    def keep_keyboard(self):
        try:
            if str(self.root.tk.call("focus", "-displayof", self.root)) or not self._window_in_front():
                return
            (self.root.focus_lastfor() or self.root).focus_force()
        except (tk.TclError, KeyError):
            pass

    def _window_in_front(self):
        """Whether the user is working in this window, and in no menu or dialog of it."""
        info = ThreadInfo(size=ctypes.sizeof(ThreadInfo))
        if not ctypes.windll.user32.GetGUIThreadInfo(0, ctypes.byref(info)):  # 0: of the program in front
            return False
        only_caret = not info.flags & ~1  # the other flags say that a menu is open, or that the window is being moved
        return only_caret and info.active == int(self.root.wm_frame(), 16)
