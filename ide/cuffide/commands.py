"""The terminal's commands, such as %RUN, and their completion."""

import os
import re
import tkinter as tk
from pathlib import Path


class CommandsMixin:
    COMMAND_ALIASES = {"CLS": "CLEAR", "DIR": "LS", "TYPE": "CAT", "?": "HELP"}

    def _init_commands(self):
        self.shell_cwd = None

    @staticmethod
    def _quote_argument(value):
        # _split_command has no escapes, so quote with whichever mark the text does not contain.
        if value and not any(char.isspace() or char in "\"'" for char in value):
            return value
        mark = "'" if '"' in value else '"'
        return f"{mark}{value}{mark}"

    def _parse_run_args(self, args):
        """Options anywhere before `--`, then the file; every word after the file that is not an option, and every
        word after `--` once the file is known, is an argument of the script (its args()). Returns the options, the
        file (a list of at most one) and the script's arguments."""
        info = self._known_flags()
        flags, files, script_args = [], [], []
        literal = False
        index = 0
        while index < len(args):
            token = args[index]
            if literal or not token.startswith("-") or token == "-":
                if files:
                    script_args.append(token)
                else:
                    files.append(token)
            elif token == "--":
                literal = True
            else:
                flags.append(token)
                if (
                    "=" not in token
                    and info.get(token, False)
                    and index + 1 < len(args)
                ):
                    index += 1
                    flags.append(args[index])
            index += 1
        return flags, files, script_args

    @staticmethod
    def _split_command(line):
        tokens, current = [], []
        quote = None
        started = False
        for char in line:
            if quote:
                if char == quote:
                    quote = None
                else:
                    current.append(char)
            elif char in "\"'":
                quote = char
                started = True
            elif char.isspace():
                if started:
                    tokens.append("".join(current))
                    current, started = [], False
            else:
                current.append(char)
                started = True
        if quote:
            raise ValueError("Unclosed quote")
        if started:
            tokens.append("".join(current))
        return tokens

    def _print(self, text="", tag=None):
        self._terminal_write(text + "\n", tag)

    def _resolve_path(self, name, want="any"):
        path = Path(os.path.expanduser(name))
        if not path.is_absolute():
            path = self._terminal_cwd() / path
        candidates = [path]
        if want != "dir" and not path.suffix:
            candidates.append(path.with_name(path.name + ".cuff"))
        for candidate in candidates:
            if want == "dir" and candidate.is_dir():
                return candidate.resolve()
            if want != "dir" and candidate.is_file():
                return candidate.resolve()
        if want != "dir" and path.is_dir():
            raise ValueError(f"Path is a directory: {name}")
        raise ValueError(
            f"Could not find {'directory' if want == 'dir' else 'file'}: {name}"
        )

    def _command_table(self):
        return {
            "RUN": (
                lambda args: self.cmd_run(args),
                "[file] [options] [arguments]",
                "Run a file (the current tab when no file is given); words after the file go to its args(), after -- even ones that start with -",
            ),
            "AST": (
                lambda args: self.cmd_run(args, ["--ast"]),
                "[file] [options]",
                "Print tokens and syntax tree without running",
            ),
            "BYTECODE": (
                lambda args: self.cmd_run(args, ["--bytecode"]),
                "[file] [options] [arguments]",
                "Run using bytecode",
            ),
            "SET": (
                self.cmd_set,
                "[options | --reset]",
                "Set persistent engine options",
            ),
            "FLAGS": (self.cmd_flags, "", "Show options supported by the engine"),
            "CD": (self.cmd_cd, "[folder]", "Change the terminal working folder"),
            "PWD": (
                lambda args: self._print(str(self._terminal_cwd())),
                "",
                "Show the working folder",
            ),
            "LS": (self.cmd_ls, "[-a] [folder]", "List folder contents"),
            "CAT": (self.cmd_cat, "<file>", "Print a file"),
            "OPEN": (self.cmd_open, "<file>...", "Open files in tabs"),
            "NEW": (lambda args: self.new_file(), "", "Create a new tab"),
            "CLEAR": (lambda args: self.terminal_clear_screen(), "", "Clear output"),
            "ENGINE": (self.cmd_engine, "[path]", "Show or change the compiler"),
            "HISTORY": (self.cmd_history, "", "Show command history"),
            "HELP": (
                self.cmd_help,
                "[command]",
                "Show the command list, or one command",
            ),
        }

    def _resolve_command(self, token):
        """An IDE command is exactly '%' + a capitalised name (or alias), such as %RUN.
        Anything else (run, %run, %Run) is not a command and returns None."""
        if not token.startswith("%") or len(token) < 2:
            return None
        head = token[1:]
        name = self.COMMAND_ALIASES.get(head, head)
        return name if name in self._command_table() else None

    def _usage_text(self, name):
        """One format everywhere: %NAME <required> [optional]."""
        usage = self._command_table()[name][1]
        return f"%{name} {usage}".rstrip()

    def run_shell_command(self, line, override=None):
        try:
            if override is not None:
                override()
                return
            tokens = self._split_command(line)
            if not tokens:
                return
            name = self._resolve_command(tokens[0])
            if name is None:
                self._print(
                    f"Unknown command: {tokens[0]} (commands are written as %NAME in "
                    "capitals, such as %RUN; enter %HELP for the list)",
                    "error",
                )
                return
            self._command_table()[name][0](tokens[1:])
        except ValueError as exc:
            self._print(str(exc), "error")
        except Exception as exc:
            self._print(f"Command failed: {exc}", "error")
        finally:
            if not self.running:
                self._prepare_command_input()

    def cmd_run(self, args, extra=()):
        flags, files, script_args = self._parse_run_args(args) if args else ([], [], [])
        path = self._resolve_path(files[0]) if files else None
        self.start_run(path, [*extra, *flags], clear=False, script_args=script_args)

    def cmd_set(self, args):
        if args in (["--reset"], ["reset"]):
            self.run_flags = []
        elif args:
            flags, files, script_args = self._parse_run_args(args)
            if files or script_args:
                raise ValueError(
                    "%SET accepts options only, for example: %SET --timeout 2000"
                )
            self.run_flags = flags
        shown = " ".join(self._quote_argument(item) for item in self.run_flags)
        self._print(f"Run options: {shown or '(none)'}")

    def cmd_flags(self, args):
        self._load_engine_flags()
        if self.engine_help_text.strip():
            self._print(self.engine_help_text.rstrip("\n"))
        else:
            self._print(
                "Could not load engine options. Check the compiler path.", "error"
            )

    def cmd_cd(self, args):
        if not args:
            self._print(str(self._terminal_cwd()))
            return
        self.shell_cwd = self._resolve_path(args[0], "dir")
        self._print(str(self.shell_cwd))

    def cmd_ls(self, args):
        show_hidden = "-a" in args
        names = [item for item in args if item != "-a"]
        directory = (
            self._resolve_path(names[0], "dir") if names else self._terminal_cwd()
        )
        try:
            entries = sorted(
                directory.iterdir(),
                key=lambda item: (not item.is_dir(), item.name.lower()),
            )
        except OSError as exc:
            raise ValueError(f"Could not read directory: {exc}")
        shown = 0
        for entry in entries:
            if entry.name.startswith(".") and not show_hidden:
                continue
            if shown >= 500:
                self._print("... (showing the first 500 entries)")
                break
            if entry.is_dir():
                self._print(f"\x1b[94m{entry.name}/\x1b[0m")
            elif entry.suffix.lower() == ".cuff":
                self._print(f"\x1b[92m{entry.name}\x1b[0m")
            else:
                self._print(entry.name)
            shown += 1
        if shown == 0:
            self._print("(empty)")

    def cmd_cat(self, args):
        if not args:
            raise ValueError("Usage: " + self._usage_text("CAT"))
        path = self._resolve_path(args[0])
        try:
            with open(path, "rb") as file:
                data = file.read(1_000_000)
        except OSError as exc:
            raise ValueError(f"Could not read file: {exc}")
        text = data.decode("utf-8", "replace").replace("\r\n", "\n").replace("\x1b", "")
        lines = text.split("\n")
        for number, line in enumerate(lines[:400], 1):
            self._print(f"\x1b[90m{number:>4}\x1b[0m  {line}")
        if len(lines) > 400:
            self._print("... (showing the first 400 lines)")

    def cmd_open(self, args):
        if not args:
            raise ValueError("Usage: " + self._usage_text("OPEN"))
        for name in args:
            self.load_file(self._resolve_path(name))

    def cmd_engine(self, args):
        if args:
            path = Path(os.path.expanduser(args[0]))
            if not path.is_absolute():
                path = self._terminal_cwd() / path
            if not path.is_file():
                raise ValueError(f"File not found: {args[0]}")
            self.engine_path = path.resolve()
            self.update_engine_status()
        self._print(
            f"Compiler: {self.engine_path}"
            + ("" if self.engine_path.is_file() else " (not found)")
        )

    def cmd_history(self, args):
        if not self.command_history:
            self._print("(no history)")
        for number, command in enumerate(self.command_history, 1):
            self._print(f"{number:>4}  {command}")

    def cmd_help(self, args):
        table = self._command_table()
        if args:
            name = self._resolve_command(
                args[0] if args[0].startswith("%") else "%" + args[0]
            )
            if name is None:
                raise ValueError(f"Unknown command: {args[0]}")
            self._print(f"Usage: {self._usage_text(name)}")
            self._print(f"  {table[name][2]}")
            return
        self._print(
            "<required>  [optional]  -  commands start with % and are written in capitals, e.g. %RUN.",
            "hint",
        )
        width = max(len(self._usage_text(name)) for name in table) + 2
        for name, (_handler, _usage, description) in table.items():
            self._print(f"  {self._usage_text(name).ljust(width)}{description}")

    def _completion_candidates(self, before_tokens, partial):
        if not before_tokens:
            # Completion always offers the exact spelling that will be recognised.
            bare = partial[1:] if partial.startswith("%") else partial
            return [
                "%" + name
                for name in self._command_table()
                if name.startswith(bare.upper())
            ]
        command = self._resolve_command(before_tokens[0])
        if command is None:
            return []
        if partial.startswith("-") and command in ("RUN", "AST", "BYTECODE", "SET"):
            return sorted(
                flag for flag in self._known_flags() if flag.startswith(partial)
            )
        if command in ("PWD", "NEW", "CLEAR", "HISTORY", "HELP", "FLAGS"):
            return []
        base_length = len(partial) - len(os.path.basename(partial.replace("\\", "/")))
        base, prefix = partial[:base_length], partial[base_length:]
        directory = Path(os.path.expanduser(base)) if base else Path(".")
        if not directory.is_absolute():
            directory = self._terminal_cwd() / directory
        try:
            entries = list(directory.iterdir())
        except OSError:
            return []
        found = []
        for entry in entries:
            name = entry.name
            if name.startswith(".") and not prefix.startswith("."):
                continue
            if not os.path.normcase(name).startswith(os.path.normcase(prefix)):
                continue
            is_dir = entry.is_dir()
            if command == "CD" and not is_dir:
                continue
            if (
                command in ("RUN", "AST", "BYTECODE", "OPEN")
                and not is_dir
                and entry.suffix.lower() != ".cuff"
            ):
                continue
            found.append(base + name + (os.sep if is_dir else ""))
        return sorted(found, key=str.lower)

    def terminal_complete(self):
        text = self.output.get("terminal_input_start", "insert")
        match = re.search(r'"[^"]*$|[^\s"]*$', text)
        token = match.group(0)
        start = match.start()
        quoted = token.startswith('"')
        partial = token[1:] if quoted else token
        try:
            before_tokens = self._split_command(text[:start])
        except ValueError:
            return "break"
        candidates = self._completion_candidates(before_tokens, partial)
        if not candidates:
            self.root.bell()
            return "break"
        common = (
            os.path.commonprefix(candidates) if len(candidates) > 1 else candidates[0]
        )
        if len(common) > len(partial) or len(candidates) == 1:
            needs_quote = quoted or any(char.isspace() for char in common)
            replacement = ('"' if needs_quote else "") + common
            if len(candidates) == 1 and not common.endswith(os.sep):
                replacement += ('"' if needs_quote else "") + " "
            self.output.delete(f"terminal_input_start+{start}c", tk.INSERT)
            self.output.insert(tk.INSERT, replacement)
            self.output.see(tk.END)
            return "break"
        current = self.output.get("terminal_input_start", "end-1c")
        self.output.delete("terminal_input_start", "end-1c")
        self.output.insert("end-1c", current + "\n")
        self.command_input_active = False
        lines, row = [], ""
        for name in candidates:
            label = os.path.basename(name.rstrip("/\\")) + (
                os.sep if name.endswith(os.sep) else ""
            )
            if name.startswith("-") or not before_tokens:
                label = name
            if row and len(row) + len(label) + 2 > 80:
                lines.append(row)
                row = ""
            row += label + "  "
        if row:
            lines.append(row.rstrip())
        self.output.insert("end-1c", "\n".join(lines) + "\n")
        self._prepare_command_input(current)
        return "break"
