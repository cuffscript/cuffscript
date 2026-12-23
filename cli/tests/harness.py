import faulthandler, os, pty, select, time, signal, struct, fcntl, termios
import pyte
import re, wcwidth

# Every wait in the suites goes through Session.pump(), so this one factor slows them all down for a slow or
# heavily loaded machine: CUFFSH_TEST_SCALE=3 waits three times as long for the shell to answer.
TIME_SCALE = float(os.environ.get("CUFFSH_TEST_SCALE", "1"))


def watch_for_hang():
    """Starts the time again after which the suite is taken to hang: CUFFSH_TEST_HANG seconds (default 300, times
    CUFFSH_TEST_SCALE). It then stops with the line it was on, so a CI run fails there and then, not at the job's time
    limit with nothing shown."""
    faulthandler.dump_traceback_later(
        float(os.environ.get("CUFFSH_TEST_HANG", "300")) * TIME_SCALE, exit=True
    )


watch_for_hang()


class WideAwareScreen(pyte.Screen):
    """pyte writes a double-width glyph into the last column instead of wrapping it
    to the next row the way xterm, VTE, Terminal.app and Windows Terminal do."""

    def draw(self, data):
        for ch in data:
            if wcwidth.wcwidth(ch) == 2 and self.cursor.x == self.columns - 1:
                self.cursor.x = self.columns  # makes pyte perform its normal wrap first
            super().draw(ch)


class WideAwareHistoryScreen(pyte.HistoryScreen):
    """Same wrap fix, but keeps the lines that scroll off the top, so tests can see
    stale copies of text left behind in the terminal's scrollback."""

    def draw(self, data):
        for ch in data:
            if wcwidth.wcwidth(ch) == 2 and self.cursor.x == self.columns - 1:
                self.cursor.x = self.columns
            super().draw(ch)


# Mode-setting sequences pyte doesn't implement (it would print them as text).
_STRIP = re.compile(rb"\x1b\[[<>]1u|\x1b\[\?u|\x1b\[c")


class Session:
    """Test harness for cuffsh. Runs a program on a real pty with a given window size and feeds everything it
    prints into a pyte terminal emulator, so tests can assert on what a user would
    actually SEE (screen text + cursor), not just on raw escape bytes."""

    def __init__(
        self,
        argv,
        cols=80,
        rows=24,
        env_extra=None,
        stdin_tty=True,
        kitty=True,
        answer_queries=True,
        history=False,
    ):
        self.kitty, self.answer_queries = kitty, answer_queries
        self.cols, self.rows = cols, rows
        self.screen = (
            WideAwareHistoryScreen(cols, rows, history=5000)
            if history
            else WideAwareScreen(cols, rows)
        )
        self.has_history = history
        self.stream = pyte.ByteStream(self.screen)
        self.raw = b""
        env = dict(os.environ)
        env["TERM"] = "xterm-256color"
        if env_extra:
            env.update(env_extra)
        pid, fd = pty.fork()
        if pid == 0:
            for k, v in env.items():
                os.environ[k] = v
            try:
                os.execvp(argv[0], argv)
            except Exception as e:
                os.write(2, f"exec failed: {e}\n".encode())
                os._exit(127)
        self.pid, self.fd = pid, fd
        fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        self.rc = None

    def pump(self, seconds=0.25):
        end = time.time() + seconds * TIME_SCALE
        while True:
            left = end - time.time()
            if left <= 0:
                break
            try:
                r, _, _ = select.select([self.fd], [], [], min(0.05, left))
            except OSError:
                break
            if self.fd in r and not self._read_once():
                return
        self._poll()

    def _read_once(self):
        """Reads what the child has printed. Returns False when the child is gone."""
        try:
            chunk = os.read(self.fd, 65536)
        except BlockingIOError:
            return True
        except OSError:
            chunk = b""
        if not chunk:
            # The other end of the pty is gone, so the child is exiting. Reading a closed pty master gives EIO on
            # Linux and end-of-file on macOS; both mean the same. The child is not reaped at the instant its
            # pty closes, so wait for it here: looking once and finding it "still running" is a race.
            self._poll(1.0 * TIME_SCALE)
            return False
        self.raw += chunk
        if self.answer_queries:
            if b"\x1b[?u" in chunk and self.kitty:
                self._write(b"\x1b[?0u")
            if b"\x1b[c" in chunk:
                self._write(b"\x1b[?62;c")
        self.stream.feed(_STRIP.sub(b"", chunk))
        return True

    def _poll(self, wait_exit=0.0):
        end = time.time() + wait_exit
        while True:
            self._poll_once()
            if self.rc is not None or time.time() >= end:
                break
            time.sleep(0.02)

    def _poll_once(self):
        if self.rc is None:
            try:
                wpid, st = os.waitpid(self.pid, os.WNOHANG)
            except ChildProcessError:
                wpid, st = self.pid, 0
            if wpid == self.pid:
                self.rc = os.WEXITSTATUS(st) if os.WIFEXITED(st) else -os.WTERMSIG(st)

    def _write(self, data):
        """Writes to the child. A child that has already exited is not an error here (macOS reports EIO for a write to a
        pty whose other end is closed; Linux accepts it): what the test checks is what the child did before it left.

        The write never blocks: while the pty takes no more input, what the child prints is read. A blocking write of a
        large input waits for the child to read it, while the child, drawing what it has read, waits for its output to be
        read once the pty's small output buffer is full (macOS), and both wait forever. A child that neither reads nor
        exits for 30 seconds (times CUFFSH_TEST_SCALE) gets the rest no more, and the test's check reports it.
        """
        view = memoryview(data)
        end = time.time() + 30 * TIME_SCALE
        flags = fcntl.fcntl(self.fd, fcntl.F_GETFL)
        fcntl.fcntl(self.fd, fcntl.F_SETFL, flags | os.O_NONBLOCK)
        try:
            while view and time.time() < end:
                try:
                    r, w, _ = select.select([self.fd], [self.fd], [], 0.05)
                except OSError:
                    return
                if self.fd in r and not self._read_once():
                    return
                if self.fd in w:
                    try:
                        view = view[os.write(self.fd, view[:4096]):]
                    except BlockingIOError:
                        pass
                    except OSError:
                        return
        finally:
            try:
                fcntl.fcntl(self.fd, fcntl.F_SETFL, flags)
            except OSError:
                pass

    def send(self, data, wait=0.15):
        if isinstance(data, str):
            data = data.encode()
        self._write(data)
        self.pump(wait)

    def text(self):
        return [l.rstrip() for l in self.screen.display]

    def transcript(self):
        """everything the user could scroll back to: scrolled-off lines + the screen"""
        top = []
        if self.has_history:
            top = [
                "".join(row[x].data for x in range(self.cols)).rstrip()
                for row in self.screen.history.top
            ]
        return top + self.text()

    def nonblank(self):
        t = self.text()
        while t and not t[-1]:
            t.pop()
        return t

    def cursor(self):
        return (self.screen.cursor.y, self.screen.cursor.x)

    def finish(self, wait=1.0):
        self.pump(wait)
        if self.rc is None:
            try:
                os.kill(self.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            try:
                _, st = os.waitpid(self.pid, 0)
                self.rc = os.WEXITSTATUS(st) if os.WIFEXITED(st) else -os.WTERMSIG(st)
            except ChildProcessError:
                pass
        try:
            os.close(self.fd)
        except OSError:
            pass
        return self.rc


SHIFT_ENTER = b"\x1b[13;2u"
UP, DOWN, RIGHT, LEFT = b"\x1b[A", b"\x1b[B", b"\x1b[C", b"\x1b[D"
