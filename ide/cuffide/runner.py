"""Running a program: the process, what it prints and reads, and stopping it."""

import codecs
import os
import queue
import shutil
import signal
import subprocess
import threading
import time
import tkinter as tk
from pathlib import Path

from .files import create_temp


class RunnerMixin:
    # Pieces of output (4 KB at most) that wait for the window. A program that prints faster than they can be shown waits
    # in its own print, and each turn of the event loop shows no more than these, so Stop always answers.
    MAX_PENDING_OUTPUT = 64
    RUN_COMMANDS = {"RUN": (), "AST": ("--ast",), "BYTECODE": ("--bytecode",)}

    def _init_runner(self):
        self.last_run_doc = None
        self.run_flags = []
        self.last_run_path = None
        self.running = False
        self.process = None
        self.pending_input_lines = []
        self.stop_event = None
        self.result_queue = queue.Queue(maxsize=self.MAX_PENDING_OUTPUT)
        self.stdin_queue = queue.Queue()
        self.temp_path = None
        self.temp_arg = None
        self.last_run_source = None
        self.last_run_dir = self.base_dir
        self.poll_job = None
        self.run_started = None

    def run_code(self, event=None, command="RUN"):
        if self.running:
            self.status_var.set("A script is already running")
            return "break"
        if self.doc is None:
            return "break"
        # Echo the same full command a user would type (%RUN <file>), but run the tab's current
        # text, so unsaved edits are included.
        extra = list(self.RUN_COMMANDS[command])
        shown = self._quote_argument(self._display_name(self.doc))
        replayable = (
            self.doc.path is not None and self.doc.path.parent == self._terminal_cwd()
        )
        return self._issue_command(
            f"%{command} {shown}",
            override=lambda: self.cmd_run([], extra),
            replayable=replayable,
        )

    def _fail_run(self, text, clear):
        if clear:
            self._set_output(text + "\n", "error")
        else:
            self._terminal_write(text + "\n", "error")
        self.status_var.set("Run Error")
        self._prepare_command_input()

    def _terminal_cwd(self):
        return Path(self.shell_cwd or self.folder or self.base_dir)

    def start_run(self, path=None, flags=(), clear=True, script_args=()):
        if self.running:
            self.status_var.set("A script is already running")
            return
        if not self.engine_path.is_file() or (
            os.name != "nt" and not os.access(self.engine_path, os.X_OK)
        ):
            engine_name = "cuffc.exe" if os.name == "nt" else "cuffc"
            self._fail_run(
                f"CuffScript compiler not found.\nChecked path: {self.engine_path}\n\n"
                f"Place {engine_name} beside the IDE, or select it from Settings > Select Compiler.",
                clear,
            )
            return

        all_flags = [*self.run_flags, *flags]
        target_doc = None
        target_path = None
        if path is None:
            target_doc = self.doc
            # A saved, unchanged tab runs from its file, so nothing is written beside it.
            if (
                target_doc is not None
                and target_doc.path is not None
                and not target_doc.dirty
                and target_doc.path.is_file()
            ):
                target_doc, target_path = None, target_doc.path
        else:
            open_doc = self._find_document(path)
            if open_doc is not None and open_doc.dirty:
                target_doc = open_doc
            else:
                target_path = path

        temp_path = None
        if target_doc is not None:
            source = target_doc.editor.get("1.0", "end-1c")
            run_dir = (
                target_doc.path.parent if target_doc.path else self._terminal_cwd()
            )
            file_descriptor = None
            try:
                file_descriptor, temp_name = create_temp(
                    run_dir, ".cuffscript_ide_", ".cuff"
                )
                temp_path = Path(temp_name)
                with os.fdopen(
                    file_descriptor, "w", encoding="utf-8", newline="\n"
                ) as temp_file:
                    file_descriptor = None
                    temp_file.write(source)
            except Exception as exc:
                if file_descriptor is not None:
                    try:
                        os.close(file_descriptor)
                    except OSError:
                        pass
                if temp_path is not None:
                    try:
                        temp_path.unlink(missing_ok=True)
                    except OSError:
                        pass
                self.temp_path = None
                self.temp_arg = None
                if isinstance(exc, PermissionError):
                    self._fail_run(
                        f"Could not run the unsaved text: {run_dir} cannot be written to, and the text is run from a "
                        "temporary file beside the script so that its modules are found.\n"
                        "Save the script in a folder you can write to (File > Save As), or undo the edits to run "
                        "the saved file.",
                        clear,
                    )
                else:
                    self._fail_run(f"Could not create a temporary file.\n{exc}", clear)
                return
            self.temp_path = temp_path
            self.temp_arg = temp_path.name
            argument = temp_path.name
            self.last_run_doc = target_doc
            self.last_run_source = source
            self.last_run_path = None
        else:
            # An ASCII name on Windows: cuffc reads its command line as UTF-16, but a compiler chosen in Settings may be
            # one from before 6.2.0, which read it in the ANSI code page.
            run_dir = target_path.parent
            argument = target_path.name
            if os.name == "nt" and not argument.isascii():
                file_descriptor = None
                try:
                    file_descriptor, temp_name = create_temp(
                        run_dir, ".cuffscript_ide_", ".cuff"
                    )
                    os.close(file_descriptor)
                    file_descriptor = None
                    temp_path = Path(temp_name)
                    shutil.copyfile(target_path, temp_path)
                    argument = temp_path.name
                except Exception as exc:
                    if file_descriptor is not None:
                        try:
                            os.close(file_descriptor)
                        except OSError:
                            pass
                    if temp_path is not None:
                        try:
                            temp_path.unlink(missing_ok=True)
                        except OSError:
                            pass
                    temp_path = None
                    if not isinstance(exc, PermissionError):
                        self.temp_path = None
                        self.temp_arg = None
                        self._fail_run(
                            f"Could not prepare the script for execution.\n{exc}", clear
                        )
                        return
                    argument = target_path.name  # a read-only folder: pass the real name, which cuffc reads as UTF-16
                self.temp_path = temp_path
                self.temp_arg = temp_path.name if temp_path else None
            else:
                self.temp_path = None
                self.temp_arg = None
            self.last_run_doc = self._find_document(target_path)
            self.last_run_source = (
                self.last_run_doc.editor.get("1.0", "end-1c")
                if self.last_run_doc is not None
                else None
            )
            self.last_run_path = target_path

        while True:
            try:
                self.result_queue.get_nowait()
            except queue.Empty:
                break

        self.pending_input_lines.clear()
        self.stdin_queue = queue.Queue()
        self.process = None
        self.last_run_dir = run_dir
        self.ansi_color = None
        self.ansi_tail = ""
        self.carriage_return = False
        self.history_index = len(self.input_history)
        self.history_draft = ""
        if clear:
            self._set_output("")
        self.command_input_active = False
        self.running = True
        self.set_terminal_cursor(True)
        self.run_started = time.monotonic()
        self.stop_event = threading.Event()
        self.output.config(state=tk.NORMAL)
        self.output.mark_set("terminal_input_start", "end-1c")
        self.output.mark_gravity("terminal_input_start", "left")
        self.output.mark_set(tk.INSERT, "end-1c")
        self.status_var.set("Running")
        self.output.focus_set()

        worker = threading.Thread(
            target=self._run_worker,
            args=(argument, temp_path, run_dir, self.stop_event, all_flags, list(script_args)),
            daemon=True,
        )
        try:
            worker.start()
        except Exception as exc:
            self.running = False
            if temp_path is not None:
                try:
                    temp_path.unlink(missing_ok=True)
                except OSError:
                    pass
            self._terminal_write(
                f"Could not start the worker thread.\n{exc}\n", "error"
            )
            self.status_var.set("Run Error")
            self._prepare_command_input()
            return
        self.poll_job = self.root.after(40, self._poll_run_result)

    def _run_worker(self, argument, cleanup_path, run_dir, stop_event, flags, script_args=()):
        process = None
        status = "finished"
        exit_code = None
        try:
            creation_options = {}
            if os.name == "nt":
                creation_options["creationflags"] = getattr(
                    subprocess, "CREATE_NEW_PROCESS_GROUP", 0
                ) | getattr(subprocess, "CREATE_NO_WINDOW", 0)
            else:
                creation_options["start_new_session"] = True
            # The script's own arguments follow it, so it gets them from args(); with none, the command line is the
            # one engines before 6.4.0 understand too.
            command = [str(self.engine_path), *flags, argument]
            if script_args or argument.startswith("-"):
                command = [str(self.engine_path), *flags, "--", argument, *script_args]
            process = subprocess.Popen(
                command,
                cwd=str(run_dir),
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                bufsize=0,
                **creation_options,
            )
            self.process = process

            def write_input():
                try:
                    while True:
                        value = self.stdin_queue.get()
                        if value is None:
                            break
                        data = memoryview((value + "\n").encode("utf-8"))
                        while data:
                            written = process.stdin.write(data)
                            if not written:
                                raise BrokenPipeError("Input pipe is closed")
                            data = data[written:]
                except (BrokenPipeError, OSError, ValueError) as exc:
                    self.result_queue.put(("input_error", str(exc)))
                finally:
                    try:
                        if process.stdin:
                            process.stdin.close()
                    except Exception:
                        pass

            input_thread = threading.Thread(target=write_input, daemon=True)
            input_thread.start()
            self.result_queue.put(("started", process))

            if stop_event.is_set():
                self._terminate_process_tree(process)

            def pump(stream, channel):
                decoder = codecs.getincrementaldecoder("utf-8")("replace")
                try:
                    while True:
                        data = os.read(stream.fileno(), 4096)
                        if not data:
                            break
                        chunk = decoder.decode(data)
                        if chunk:
                            self.result_queue.put(("stream", channel, chunk))
                    tail = decoder.decode(b"", final=True)
                    if tail:
                        self.result_queue.put(("stream", channel, tail))
                except Exception as exc:
                    self.result_queue.put(
                        ("stream", "error", f"\n[Output read error] {exc}\n")
                    )
                finally:
                    try:
                        stream.close()
                    except Exception:
                        pass

            stdout_thread = threading.Thread(
                target=pump, args=(process.stdout, "stdout"), daemon=True
            )
            stderr_thread = threading.Thread(
                target=pump, args=(process.stderr, "stderr"), daemon=True
            )
            stdout_thread.start()
            stderr_thread.start()
            exit_code = process.wait()
            self.stdin_queue.put(None)
            input_thread.join(timeout=1.0)
            # What the program printed last may still be waiting for the window to show what came before it.
            patience = time.monotonic() + 2.0
            while (
                stdout_thread.is_alive() or stderr_thread.is_alive()
            ) and time.monotonic() < patience:
                (stdout_thread if stdout_thread.is_alive() else stderr_thread).join(timeout=0.05)
                if self.result_queue.full():
                    patience = time.monotonic() + 2.0
            if stdout_thread.is_alive() or stderr_thread.is_alive():
                self._terminate_process_tree(process, force=True)
                stdout_thread.join(timeout=1.0)
                stderr_thread.join(timeout=1.0)
                if stdout_thread.is_alive() or stderr_thread.is_alive():
                    self.result_queue.put(
                        (
                            "stream",
                            "error",
                            "\n[Output warning] A child process kept an output pipe open.\n",
                        )
                    )
            if stop_event.is_set():
                status = "stopped"
        except Exception as exc:
            status = "error"
            self.result_queue.put(("stream", "error", f"\n[Run error] {exc}\n"))
            if process is not None:
                self._terminate_process_tree(process, force=True)
                if process.poll() is None:
                    try:
                        process.wait(timeout=2.0)
                    except Exception:
                        pass
                try:
                    if process.stdin:
                        process.stdin.close()
                except Exception:
                    pass
            try:
                self.stdin_queue.put_nowait(None)
            except Exception:
                pass
        finally:
            if cleanup_path is not None:
                try:
                    cleanup_path.unlink(missing_ok=True)
                except Exception:
                    pass
            self.result_queue.put(("finished", status, exit_code, argument))

    def _poll_run_result(self):
        if self.closing:
            return
        finished = None
        grouped = []
        for _ in range(self.MAX_PENDING_OUTPUT):
            try:
                event = self.result_queue.get_nowait()
            except queue.Empty:
                break
            if event[0] == "started":
                self.process = event[1]
                pending = self.pending_input_lines[:]
                self.pending_input_lines.clear()
                for value in pending:
                    self.stdin_queue.put(value)
            elif event[0] == "input_error":
                self.status_var.set("The program is no longer accepting input")
            elif event[0] == "stream":
                channel = event[1]
                tag = "error" if channel == "stderr" or channel == "error" else None
                if grouped and grouped[-1][0] == tag:
                    grouped[-1][1].append(event[2])
                else:
                    grouped.append([tag, [event[2]]])
            elif event[0] == "finished":
                finished = event[1:]
        for tag, pieces in grouped:
            self._terminal_write("".join(pieces), tag)
        if finished is None:
            self.poll_job = self.root.after(40, self._poll_run_result)
            return

        result_status, exit_code, temp_name = finished
        self.poll_job = None
        self.process = None
        self.running = False
        self.set_terminal_cursor(False)
        elapsed = (
            self.format_elapsed(time.monotonic() - self.run_started)
            if self.run_started is not None
            else ""
        )
        self.run_started = None
        if result_status == "stopped":
            message = "Stopped"
        elif result_status == "error":
            message = "Run Error"
        elif exit_code == 0:
            message = "Finished"
        elif exit_code is not None:
            message = f"Exited with code {exit_code}"
        else:
            message = "Exited"
        self.status_var.set(f"{message} · {elapsed}" if elapsed else message)
        self._prepare_command_input()
        self.output.see(tk.END)
        self.output.mark_set(tk.INSERT, "end-1c")
        self.update_title()

    @staticmethod
    def format_elapsed(seconds):
        if seconds < 60:
            return f"{seconds:.2f}s"
        minutes, rest = divmod(seconds, 60)
        return f"{int(minutes)}m {rest:.1f}s"

    def stop_code(self, event=None):
        if not self.running:
            return "break"
        if self.stop_event is not None:
            self.stop_event.set()
        process = self.process
        if process is not None:
            self._terminate_process_tree(process)
            self.root.after(900, self._force_kill_process, process)
        self.status_var.set("Stopping process...")
        return "break"

    def _terminate_process_tree(self, process, force=False):
        try:
            if os.name == "nt":
                if process.poll() is None:
                    command = ["taskkill", "/PID", str(process.pid), "/T"]
                    if force:
                        command.append("/F")
                    subprocess.Popen(
                        command,
                        stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL,
                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                    )
                    if not force:
                        try:
                            process.terminate()
                        except OSError:
                            pass
            else:
                os.killpg(process.pid, signal.SIGKILL if force else signal.SIGTERM)
        except (OSError, subprocess.SubprocessError):
            if process.poll() is None:
                try:
                    process.kill() if force else process.terminate()
                except OSError:
                    pass

    def _force_kill_process(self, process):
        if process.poll() is None:
            self._terminate_process_tree(process, force=True)
