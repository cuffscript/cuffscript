"""The Explorer: the tree of a folder, and what its menu does with files."""

import os
import shutil
import subprocess
import sys
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, simpledialog

from .files import (
    check_name, delete_path, disk_stamp, is_directory, is_link, moved_path, parts_below, resolve_folder,
    unique_copy_path,
)


class ExplorerMixin:
    def _init_explorer(self):
        self.folder = None
        self.tree_paths = {}
        self.tree_listed = {}  # what each folder that was read held then
        self.tree_refreshed = 0.0
        self.tree_job = None

    def _make_icons(self):
        def draw(shapes):
            image = tk.PhotoImage(master=self.root, width=16, height=16)
            for color, x1, y1, x2, y2 in shapes:
                image.put(color, to=(x1, y1, x2, y2))
            return image

        def page(edge, fill, line):
            return draw(
                [
                    (edge, 3, 1, 13, 15),
                    (fill, 4, 2, 12, 14),
                    (line, 5, 5, 11, 6),
                    (line, 5, 8, 11, 9),
                    (line, 5, 11, 9, 12),
                ]
            )

        self.icon_folder = draw(
            [
                ("#c9962b", 1, 3, 7, 5),
                ("#c9962b", 1, 4, 15, 13),
                ("#f1c65a", 2, 5, 14, 12),
            ]
        )
        self.icon_file = page("#8a8a8a", "#ffffff", "#b0b0b0")
        self.icon_cuff = page("#7b3fb5", "#f1e8fa", "#7b3fb5")

    def _icon_for(self, path, is_dir):
        if is_dir:
            return self.icon_folder
        return self.icon_cuff if path.suffix.lower() == ".cuff" else self.icon_file

    def show_explorer(self, event=None):
        return self.show_side_panel("explorer")

    def open_folder(self, event=None):
        start = self.folder or (
            self.current_file_path.parent if self.current_file_path else self.base_dir
        )
        chosen = filedialog.askdirectory(
            parent=self.root, title="Open Folder", initialdir=str(start)
        )
        if chosen:
            self.set_folder(Path(chosen))
        return "break"

    def set_folder(self, path):
        self.folder = path.resolve()
        self.refresh_tree()

    def list_directory(self, path):
        try:
            entries = [
                entry
                for entry in path.iterdir()
                if not entry.name.startswith(".") and entry.name != "__pycache__"
            ]
        except OSError:
            return []
        entries.sort(key=lambda entry: (not is_directory(entry), entry.name.lower()))
        return entries[:2000]

    def populate_tree(self, item, expanded=frozenset()):
        self.tree.delete(*self.tree.get_children(item))
        self.tree_listed[item] = self.list_directory(self.tree_paths[item])
        for child in self.tree_listed[item]:
            is_dir = is_directory(child)
            child_item = self.tree.insert(
                item, tk.END, text=child.name, image=self._icon_for(child, is_dir)
            )
            self.tree_paths[child_item] = child
            if not is_dir:
                continue
            if child in expanded:
                self.tree.item(child_item, open=True)
                self.populate_tree(child_item, expanded)
            else:
                self.tree.insert(child_item, tk.END, text="")

    def refresh_tree(self):
        expanded = {
            path
            for item, path in self.tree_paths.items()
            if self.tree.exists(item) and self.tree.item(item, "open")
        }
        selected = set(self._selected_paths())
        scroll = self.tree.yview()[0]
        self.tree_refreshed = time.monotonic()
        self.tree.delete(*self.tree.get_children())
        self.tree_paths.clear()
        self.tree_listed.clear()
        if self.folder is not None and not is_directory(self.folder):
            self.folder = None
        if self.folder is None:
            self.tree_view.pack_forget()
            self.empty_view.pack(fill=tk.BOTH, expand=True)
            return
        self.empty_view.pack_forget()
        self.tree_view.pack(fill=tk.BOTH, expand=True)
        root_item = self.tree.insert(
            "",
            tk.END,
            text=self.folder.name or str(self.folder),
            open=True,
            image=self.icon_folder,
        )
        self.tree_paths[root_item] = self.folder
        self.populate_tree(root_item, expanded)
        restored = [item for item, path in self.tree_paths.items() if path in selected]
        if restored:
            self.tree.selection_set(restored)
        self.tree.update_idletasks()
        self.tree.yview_moveto(scroll)

    def on_tree_open(self, event=None):
        item = self.tree.focus()
        children = self.tree.get_children(item)
        if len(children) == 1 and children[0] not in self.tree_paths:
            self.populate_tree(item)

    def on_tree_double_click(self, event):
        path = self.tree_paths.get(self.tree.identify_row(event.y))
        if path is None or is_directory(path):
            return None
        self.open_path(path)
        return "break"

    def on_tree_return(self, event=None):
        item = self.tree.focus()
        path = self.tree_paths.get(item)
        if path is None:
            return "break"
        if is_directory(path):
            opened = not self.tree.item(item, "open")
            self.tree.item(item, open=opened)
            if opened:
                self.on_tree_open()
        else:
            self.open_path(path)
        return "break"

    def _item_for_path(self, path):
        for item, candidate in self.tree_paths.items():
            if candidate == path and self.tree.exists(item):
                return item
        return None

    def _expand_to(self, path):
        """Open the folders down to path (loading them if needed) and return its row."""
        if self.folder is None:
            return None
        try:
            relative = path.relative_to(self.folder)
        except ValueError:
            return None
        item = next(iter(self.tree.get_children("")), None)
        for part in relative.parts:
            if item is None:
                return None
            children = self.tree.get_children(item)
            if len(children) == 1 and children[0] not in self.tree_paths:
                self.populate_tree(item)
            self.tree.item(item, open=True)
            item = next(
                (
                    child
                    for child in self.tree.get_children(item)
                    if child in self.tree_paths and self.tree_paths[child].name == part
                ),
                None,
            )
        return item

    def select_in_tree(self, path, expand=False):
        item = self._item_for_path(path)
        if item is None and expand:
            item = self._expand_to(path)
        if item is not None:
            self.tree.selection_set(item)
            self.tree.see(item)

    def on_root_focus_in(self, event):
        # Files change outside the IDE (the terminal, a file manager); catch up when the window
        # comes back to the front, at most once a second. The window is drawn first.
        if (
            event.widget is self.root
            and self.tree_job is None
            and time.monotonic() - self.tree_refreshed > 1.0
        ):
            self.tree_job = self.root.after(200, self._catch_up_tree)

    def _catch_up_tree(self):
        self.tree_job = None
        if self.folder is None or not self.sidebar_visible or self.side_panel != "explorer":
            return
        self.tree_refreshed = time.monotonic()
        if not is_directory(self.folder) or any(
            self.tree.exists(item) and self.list_directory(self.tree_paths[item]) != listed
            for item, listed in self.tree_listed.items()
        ):
            self.refresh_tree()

    def _selected_paths(self):
        return [
            self.tree_paths[item]
            for item in self.tree.selection()
            if item in self.tree_paths
        ]

    def _creation_dir(self, paths):
        if len(paths) == 1:
            return paths[0] if is_directory(paths[0]) else paths[0].parent
        return self.folder

    def _ask_name(self, title, prompt, initial=""):
        while True:
            value = simpledialog.askstring(
                title, prompt, initialvalue=initial, parent=self.root
            )
            if value is None:
                return None
            try:
                return check_name(value)
            except ValueError as exc:
                messagebox.showerror(title, str(exc), parent=self.root)
                initial = value

    def _after_move(self, old_base, new_base):
        """Keep open tabs and the terminal folder pointing at the files that were moved."""
        for doc in self.docs:
            if doc.path is None:
                continue
            moved = moved_path(doc.path, old_base, new_base)
            if moved is not None:
                doc.path = moved
                doc.disk_stamp = disk_stamp(moved)
                self._refresh_tab(doc)
        for attribute in ("shell_cwd", "last_run_path"):
            current = getattr(self, attribute, None)
            if current:
                moved = moved_path(Path(current), old_base, new_base)
                if moved is not None:
                    setattr(self, attribute, moved)
        if self.doc is not None:
            self.update_title()

    def _detach_document(self, doc):
        """The file behind a tab is gone: the tab keeps its text as an unsaved document."""
        doc.untitled_number = self._free_number()
        doc.path = None
        doc.disk_stamp = None
        doc.dirty = True
        self._refresh_tab(doc)

    def _fs_changed(self, select=None):
        self.refresh_tree()
        if select is not None:
            self.select_in_tree(select, expand=True)

    def explorer_new_file(self, directory=None):
        directory = directory or self.folder
        if directory is None:
            return "break"
        name = self._ask_name(
            "New File", f"File name (in {directory.name or directory}):"
        )
        if name is None:
            return "break"
        if not Path(name).suffix and not name.startswith("."):
            name += ".cuff"
        target = directory / name
        try:
            os.close(os.open(target, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o666))
        except FileExistsError:
            messagebox.showerror(
                "New File", f'"{name}" already exists here.', parent=self.root
            )
            return "break"
        except OSError as exc:
            messagebox.showerror(
                "New File", f"Could not create the file.\n{exc}", parent=self.root
            )
            return "break"
        self._fs_changed(select=target)
        self.load_file(target)
        self.status_var.set(f"Created {name}")
        return "break"

    def explorer_new_folder(self, directory=None):
        directory = directory or self.folder
        if directory is None:
            return "break"
        name = self._ask_name(
            "New Folder", f"Folder name (in {directory.name or directory}):"
        )
        if name is None:
            return "break"
        target = directory / name
        try:
            os.mkdir(target)
        except FileExistsError:
            messagebox.showerror(
                "New Folder", f'"{name}" already exists here.', parent=self.root
            )
            return "break"
        except OSError as exc:
            messagebox.showerror(
                "New Folder", f"Could not create the folder.\n{exc}", parent=self.root
            )
            return "break"
        self._fs_changed(select=target)
        self.status_var.set(f"Created {name}/")
        return "break"

    def explorer_rename(self):
        paths = self._selected_paths()
        if len(paths) != 1 or paths[0] == self.folder:
            self.status_var.set("Select one file or folder to rename")
            return "break"
        old = paths[0]
        name = self._ask_name("Rename", f'New name for "{old.name}":', old.name)
        if name is None or name == old.name:
            return "break"
        new = old.with_name(name)
        if os.path.lexists(new) and not (
            old.name.lower() == name.lower() and os.path.samefile(old, new)
        ):
            messagebox.showerror(
                "Rename", f'"{name}" already exists here.', parent=self.root
            )
            return "break"
        old_base = resolve_folder(old)
        try:
            os.rename(old, new)
        except OSError as exc:
            messagebox.showerror(
                "Rename", f"Could not rename.\n{exc}", parent=self.root
            )
            return "break"
        self._after_move(old_base, old_base.with_name(name))
        self._fs_changed(select=new)
        self.status_var.set(f"Renamed to {name}")
        return "break"

    def explorer_duplicate(self):
        paths = self._selected_paths()
        if len(paths) != 1 or paths[0] == self.folder:
            self.status_var.set("Select one file or folder to duplicate")
            return "break"
        source = paths[0]
        target = unique_copy_path(source)
        try:
            if is_directory(source) and not source.is_symlink():
                shutil.copytree(source, target, symlinks=True)
            else:
                shutil.copy2(source, target)
        except (OSError, shutil.Error) as exc:
            messagebox.showerror(
                "Duplicate", f"Could not copy.\n{exc}", parent=self.root
            )
            self._fs_changed()
            return "break"
        self._fs_changed(select=target)
        self.status_var.set(f"Created {target.name}")
        return "break"

    def explorer_delete(self):
        selected = [path for path in self._selected_paths() if path != self.folder]
        targets = []
        for path in sorted(set(selected), key=lambda item: len(item.parts)):
            if not any(parts_below(path, kept) is not None for kept in targets):
                targets.append(path)
        if not targets:
            self.status_var.set("Select the files or folders to delete")
            return "break"
        names = [
            item.name + ("/" if is_directory(item) and not is_link(item) else "")
            for item in targets
        ]
        shown = "\n".join("    " + name for name in names[:8])
        if len(names) > 8:
            shown += f"\n    ... and {len(names) - 8} more"
        bases = [resolve_folder(item) for item in targets]
        open_tabs = [
            doc
            for doc in self.docs
            if doc.path is not None
            and any(parts_below(doc.path, base) is not None for base in bases)
        ]
        if len(targets) == 1:
            what = (
                "this folder and everything in it"
                if names[0].endswith("/")
                else "this link"
                if is_link(targets[0])
                else "this file"
            )
        else:
            what = f"these {len(targets)} items"
        message = f"Permanently delete {what}?\n\n{shown}\n\nThis cannot be undone."
        if open_tabs:
            message += (
                f"\n\n{len(open_tabs)} open tab(s) will stay open with their text, "
                "as unsaved documents."
            )
        if not messagebox.askyesno(
            "Delete", message, icon="warning", default="no", parent=self.root
        ):
            return "break"
        failures = []
        for item in targets:
            try:
                delete_path(item)
            except OSError as exc:
                failures.append(f"{item.name}: {exc.strerror or exc}")
        for doc in open_tabs:
            if not os.path.exists(doc.path):
                self._detach_document(doc)
        if self.doc is not None:
            self.update_title()
        cwd = getattr(self, "shell_cwd", None)
        if cwd and not os.path.isdir(cwd):
            self.shell_cwd = None
        self._fs_changed()
        if failures:
            messagebox.showerror(
                "Delete",
                "Some items could not be deleted:\n\n" + "\n".join(failures[:10]),
                parent=self.root,
            )
        else:
            self.status_var.set(f"Deleted {len(targets)} item(s)")
        return "break"

    def explorer_copy_path(self, paths, relative=False):
        base = self.folder
        lines = [
            os.path.relpath(path, base) if relative and base else str(path)
            for path in paths
        ]
        try:
            self.root.clipboard_clear()
            self.root.clipboard_append("\n".join(lines))
            self.status_var.set("Copied path" if len(lines) == 1 else "Copied paths")
        except tk.TclError:
            self.status_var.set("Could not access the clipboard")

    def explorer_reveal(self, path):
        folder = is_directory(path)
        try:
            if sys.platform == "win32":
                command = ["explorer", str(path) if folder else f"/select,{path}"]
            elif sys.platform == "darwin":
                command = ["open", str(path)] if folder else ["open", "-R", str(path)]
            else:
                command = ["xdg-open", str(path if folder else path.parent)]
            subprocess.Popen(
                command,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except (OSError, ValueError):
            self.status_var.set("Could not open the file manager")

    def show_tree_menu(self, event):
        if self.folder is None:
            return "break"
        row = self.tree.identify_row(event.y)
        if row:
            if row not in self.tree.selection():
                self.tree.selection_set(row)
            self.tree.focus(row)
        else:
            self.tree.selection_set(())
        paths = self._selected_paths()
        single = paths[0] if len(paths) == 1 else None
        editable = [path for path in paths if path != self.folder]
        directory = self._creation_dir(paths)
        menu = self.tree_menu
        menu.delete(0, tk.END)

        def add(label, command, enabled=True, accelerator=None):
            options = {"label": label, "command": command}
            options["state"] = tk.NORMAL if enabled else tk.DISABLED
            if accelerator:
                options["accelerator"] = accelerator
            menu.add_command(**options)

        def add_creation():
            add("New File...", lambda: self.explorer_new_file(directory))
            add("New Folder...", lambda: self.explorer_new_folder(directory))

        delete_key = "⌫" if sys.platform == "darwin" else "Del"
        if not paths:
            add_creation()
            menu.add_separator()
            add("Open in Terminal", lambda: self.open_in_terminal(self.folder))
            add("Reveal in File Manager", lambda: self.explorer_reveal(self.folder))
        elif single is not None:
            is_folder = is_directory(single)
            if is_folder:
                add("Open in Terminal", lambda: self.open_in_terminal(single))
            else:
                add("Open", lambda: self.open_path(single))
                if single.suffix.lower() == ".cuff":
                    add("Run", lambda: self.run_path(single))
            menu.add_separator()
            add_creation()
            menu.add_separator()
            add("Rename...", self.explorer_rename, bool(editable), "F2")
            add("Duplicate", self.explorer_duplicate, bool(editable))
            add("Delete", self.explorer_delete, bool(editable), delete_key)
            menu.add_separator()
            add("Copy Path", lambda: self.explorer_copy_path(paths))
            add("Copy Relative Path", lambda: self.explorer_copy_path(paths, True))
            add("Reveal in File Manager", lambda: self.explorer_reveal(single))
        else:
            add(
                f"Delete {len(editable)} Items" if editable else "Delete",
                self.explorer_delete,
                bool(editable),
                delete_key,
            )
            menu.add_separator()
            add("Copy Paths", lambda: self.explorer_copy_path(paths))
            add("Copy Relative Paths", lambda: self.explorer_copy_path(paths, True))
        menu.add_separator()
        add("Refresh", self.refresh_tree)
        try:
            menu.tk_popup(event.x_root, event.y_root)
        finally:
            menu.grab_release()
        return "break"

    def open_in_terminal(self, directory):
        self._issue_command(f"%CD {self._quote_argument(str(directory))}")

    def run_path(self, path):
        self._issue_command(f"%RUN {self._quote_argument(str(path))}")
