"""Exercise the executable and real ncurses sessions through a pseudo-terminal."""
import errno
import fcntl
import os
from pathlib import Path
import pty
import select
import signal
import struct
import subprocess
import tempfile
import termios
import time
import unittest

PROGRAM = os.path.abspath(os.environ.get("MINIVI", "./minivi"))
RUSSIAN = os.environ.get("TEST_LANGUAGE") == "ru"
ENV = dict(os.environ, TERM="xterm", LC_ALL="ru_RU.UTF-8" if RUSSIAN else "C.UTF-8",
           LANGUAGE="ru" if RUSSIAN else "en")


class Terminal:
    def __init__(self, *arguments):
        try:
            self.master, slave = pty.openpty()
        except OSError as error:
            raise unittest.SkipTest(f"Pseudo-terminal unavailable: {error}") from error
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 0, 0))
        self.process = subprocess.Popen([PROGRAM, *map(str, arguments)], env=ENV,
                                        stdin=slave, stdout=slave, stderr=slave)
        os.close(slave)
        self.output = b""
        mode = "ОБЫЧНЫЙ" if RUSSIAN else "NORMAL"
        deadline = time.monotonic() + 10
        while mode.encode() not in self.output:
            self.drain()
            if self.process.poll() is not None or time.monotonic() > deadline:
                self.close()
                raise AssertionError(f"No editor screen: {self.output!r}")

    def drain(self):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline and select.select([self.master], [], [], 0.1)[0]:
            try:
                data = os.read(self.master, 65536)
            except OSError as error:
                if error.errno == errno.EIO:
                    return
                raise
            if not data:
                return
            self.output += data

    def send(self, keys):
        os.write(self.master, keys.encode())
        self.drain()

    def finish(self):
        self.drain()
        status = self.process.wait(timeout=10)
        if status != 0:
            raise AssertionError(f"Editor exit {status}: {self.output!r}")

    def close(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait(timeout=10)
        os.close(self.master)


class CommandLine(unittest.TestCase):
    def command(self, *args):
        return subprocess.run([PROGRAM, *map(str, args)], env=ENV, capture_output=True,
                              timeout=10)

    def test_help_version_and_documentation(self):
        result = self.command("--help")
        self.assertEqual(result.returncode, 0)
        self.assertIn("Использование" if RUSSIAN else "Usage", result.stdout.decode())
        self.assertIn(b"--dump", result.stdout)
        self.assertEqual(self.command("--version").stdout.strip(), b"minivi 0.1.0")
        page = self.command("--help-md")
        self.assertEqual(page.returncode, 0)
        self.assertIn(b"@mainpage MiniVi", page.stdout)
        self.assertIn(b"Usage: minivi", page.stdout)

    def test_invalid_cli_and_no_terminal(self):
        for args in [("--unknown",), ("--dump",), ("one", "two"), ()]:
            with self.subTest(args=args):
                result = self.command(*args)
                self.assertNotEqual(result.returncode, 0)
                self.assertTrue(result.stderr)

    def test_dump_and_invalid_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "текст.txt"
            path.write_text("Hello\nПривет 🙂\n", encoding="utf-8")
            result = self.command("--dump", path)
            self.assertEqual(result.returncode, 0)
            self.assertEqual(result.stdout, path.read_bytes())
            path.write_bytes(b"abc\x00def")
            result = self.command("--dump", path)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Не удалось открыть" if RUSSIAN else "Cannot open", result.stderr.decode())


class Interactive(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.path = Path(self.directory.name) / "file.txt"

    def terminal(self, *args):
        terminal = Terminal(*args)
        self.addCleanup(terminal.close)
        return terminal

    def test_insert_save_and_resize(self):
        t = self.terminal(self.path)
        t.send("i")
        t.send("Hello\nПривет 🙂")
        fcntl.ioctl(t.master, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 100, 0, 0))
        t.process.send_signal(signal.SIGWINCH)
        t.drain()
        t.send("\x1b")
        t.send(":wq\r")
        t.finish()
        self.assertEqual(self.path.read_text(), "Hello\nПривет 🙂")

    def test_unsaved_quit_guard(self):
        self.path.write_text("original")
        t = self.terminal(self.path)
        t.send("iX")
        t.send("\x1b")
        t.send(":q\r")
        self.assertIsNone(t.process.poll())
        self.assertIn(("Несохранённые изменения" if RUSSIAN else "Unsaved changes").encode(), t.output)
        t.send(":q!\r")
        t.finish()
        self.assertEqual(self.path.read_text(), "original")

    def test_delete_undo_and_search(self):
        self.path.write_text("first\nsecond\nthird")
        t = self.terminal(self.path)
        t.send("dd")
        t.send("u")
        t.send("/second\r")
        t.send("x")
        t.send(":wq\r")
        t.finish()
        self.assertEqual(self.path.read_text(), "first\necond\nthird")

    def test_new_filename(self):
        t = self.terminal()
        t.send("iтекст")
        t.send("\x1b")
        t.send(f":wq {self.path}\r")
        t.finish()
        self.assertEqual(self.path.read_text(), "текст")

    def test_read_only(self):
        self.path.write_text("keep")
        t = self.terminal("-R", self.path)
        t.send("ix")
        t.send(":w\r")
        self.assertIn(("Режим чтения" if RUSSIAN else "Read-only mode").encode(), t.output)
        t.send(":q\r")
        t.finish()
        self.assertEqual(self.path.read_text(), "keep")


if __name__ == "__main__":
    unittest.main(verbosity=2)
