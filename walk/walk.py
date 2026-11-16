#!/usr/bin/env python3
"""Walks the codelab as a reader would.

It opens three terminals, types every command of the page into the terminal the page names, and holds what each
terminal prints against the output the page shows. Run it from a fresh copy of this repo, on a computer set up as the
page's "Set up" says:

    python3 walk/walk.py

The page says what to do in comments before its blocks:

    <!-- host -->          type the block's lines in the host terminal; each must succeed
    <!-- host: nonzero --> the same, but the last line must end with a status that isn't 0
    <!-- qnx -->           type them at the QNX console
    <!-- qnx: stays -->    the same, for a command that doesn't return
    <!-- qnx: ctrl-c -->   press Ctrl-C at the QNX console, where the command must still be running
    <!-- wire: open -->    type the block in the wire terminal, where it stays
    <!-- wire: type -->    type the block's text down the wire
    <!-- wire: ctrl-c -->  press Ctrl-C in the wire terminal
    <!-- wire: lacks x --> the wire terminal has not printed x
    <!-- expect: host -->  each line of the block is in what that terminal printed since its last block, and for
                           the wire since it was opened; "..." stands for anything on the same line (also qnx, wire)
    <!-- bench: start -->  type the block in the QNX terminal and wait for QNX to boot
    <!-- bench: stop -->   press Ctrl-a x there
    <!-- code: path -->    the block is in that file, word for word
    <!-- add: path after "x" -->  the reader's edit: put the block into that file, after its one line x
    <!-- walk: skip -->    not walked: installing packages, cloning this repo

It types as fast as the terminals answer, with two waits a reader has anyway: 2 seconds to change terminals, and
QNX's sshd being up after a boot.
"""
import os
import pty
import re
import socket
import sys
import threading
import time

PAGE = "markdown/first-qnx-driver-no-board/first-qnx-driver-no-board.md"
LOG = "walk/log"


class Terminal:
    """A shell in a terminal of its own. What it prints is kept, and a prompt that carries the last command's exit
    status says when a command has returned."""

    def __init__(self, name):
        self.out, self.mark = "", 0
        self.prompt = self.shell = re.compile(r"\[(\d+)\]%s\$ \Z" % name)
        pid, self.fd = pty.fork()
        if pid == 0:
            os.environ.update(TERM="dumb", PS1="[$?]%s$ " % name)
            os.execvp("bash", ["bash", "--norc", "--noprofile", "--noediting"])
        self.log = open(f"{LOG}/{name}.txt", "w")
        threading.Thread(target=self.read, daemon=True).start()
        self.returned(10)

    def read(self):
        while True:
            try:
                data = os.read(self.fd, 65536)
            except OSError:
                return
            text = data.decode(errors="replace").replace("\r", "")
            self.out += text
            self.log.write(text)
            self.log.flush()

    def type(self, text):
        os.write(self.fd, text.encode())

    def returned(self, seconds):
        """The exit status once the prompt is back, or None if it isn't back in time."""
        end = time.time() + seconds
        while time.time() < end:
            at = self.prompt.search(self.out, self.mark)
            if at:
                return int(at.group(1))
            time.sleep(0.05)
        return None

    def run(self, line, seconds):
        self.mark = len(self.out)
        self.type(line + "\n")
        return self.returned(seconds)

    def stay(self, line):
        self.mark = len(self.out)
        self.type(line + "\n")
        time.sleep(1)

    def since(self):
        return self.out[self.mark:]


class Walk:
    def __init__(self):
        os.makedirs(LOG, exist_ok=True)
        self.host, self.qnx, self.wire = Terminal("host"), Terminal("bench"), Terminal("wire")
        self.terminals = {"host": self.host, "qnx": self.qnx, "wire": self.wire}
        self.where, self.failed, self.passed, self.at = "", [], 0, None

    def fail(self, what, shown=""):
        self.failed.append(f"{self.where}: {what}")
        print(f"  FAIL  {what}")
        for line in shown.strip().splitlines()[-25:]:
            print(f"        | {line}")

    def ok(self, what):
        self.passed += 1
        print(f"  ok    {what}")

    def lines(self, terminal, block, seconds, nonzero=False):
        start = len(terminal.out)
        for line in block:
            status = terminal.run(line, seconds)
            if status is None:
                self.fail(f"did not return in {seconds} s: {line}", terminal.since())
                terminal.type("\x03")
                terminal.returned(10)
            elif terminal is self.host and bool(status) != (nonzero and line is block[-1]):
                self.fail(f"ended with {status}: {line}", terminal.since())
        terminal.mark = start

    def interrupt(self, terminal):
        if terminal.returned(0.1) is not None:
            self.fail("the command had already returned", terminal.since())
        terminal.type("\x03")
        terminal.returned(10)

    def expect(self, name, block):
        terminal = self.terminals[name]
        wanted = [line.strip() for line in block if line.strip()]
        patterns = [re.compile("[^\n]*".join(r"\s+".join(map(re.escape, part.split())) for part in line.split("..."))) for line in wanted]
        end = time.time() + 15
        while True:
            missing = [line for line, pattern in zip(wanted, patterns) if not pattern.search(terminal.since())]
            if not missing or time.time() > end:
                break
            time.sleep(0.2)
        if missing:
            self.fail(f"the {name} terminal doesn't show: " + " / ".join(missing), terminal.since())
        else:
            self.ok(f"the {name} terminal shows: " + " / ".join(wanted))

    def boot(self, block):
        self.qnx.prompt = re.compile(r"\[(\d+)\]qnx# \Z")
        self.qnx.mark = len(self.qnx.out)
        self.qnx.type(block[0] + "\n")
        end = time.time() + 120
        while "Startup complete" not in self.qnx.since() and time.time() < end:
            time.sleep(0.2)
        self.qnx.type("\n")
        time.sleep(1)
        if self.qnx.run("PS1='[$?]qnx# '", 20) is None:
            self.fail("QNX did not boot to a prompt", self.qnx.since())
            return
        # A reader needs longer than this to change terminals: QNX's sshd starts a moment after the prompt.
        while time.time() < end:
            try:
                with socket.create_connection(("127.0.0.1", 2222), timeout=2) as s:
                    s.settimeout(2)
                    if s.recv(4) == b"SSH-":
                        break
            except OSError:
                pass
            time.sleep(1)
        self.ok("QNX booted")

    def do(self, marker, block):
        kind, _, rest = (part.strip() for part in marker.partition(":"))
        if kind == "walk":
            return
        terminal = {"bench": "qnx"}.get(kind, kind)
        if terminal in self.terminals and rest.split()[:1] != ["lacks"]:
            if self.at not in (None, terminal):
                time.sleep(2)
            self.at = terminal
        if kind == "code":
            if "\n".join(block) in open(rest).read():
                self.ok(f"{rest} holds the block that starts: {block[0].strip()[:60]}")
            else:
                self.fail(f"{rest} doesn't hold the block that starts: {block[0].strip()[:60]}")
        elif kind == "add":
            path, line = re.fullmatch(r'(\S+) after "(.*)"', rest).groups()
            before, found, after = open(path).read().partition(line + "\n")
            if not found or line + "\n" in after:
                self.fail(f"{path} doesn't have exactly one line: {line}")
            else:
                open(path, "w").write(before + found + "\n".join(block) + "\n" + after)
        elif kind == "expect":
            self.expect(rest, block)
        elif kind == "host":
            self.lines(self.host, block, 300, nonzero=rest == "nonzero")
        elif marker == "qnx":
            self.lines(self.qnx, block, 60)
        elif marker == "qnx: stays":
            self.qnx.stay(block[0])
        elif marker == "qnx: ctrl-c":
            self.interrupt(self.qnx)
        elif marker == "wire: open":
            self.wire.stay(block[0])
        elif marker == "wire: type":
            self.wire.type("\n".join(block) + "\n")
        elif marker == "wire: ctrl-c":
            self.interrupt(self.wire)
        elif marker.startswith("wire: lacks "):
            time.sleep(2)
            text = marker[len("wire: lacks "):]
            if text in self.wire.since():
                self.fail(f"the wire terminal shows: {text}", self.wire.since())
            else:
                self.ok(f"the wire terminal doesn't show: {text}")
        elif marker == "bench: start":
            self.boot(block)
        elif marker == "bench: stop":
            self.qnx.prompt = self.qnx.shell
            self.qnx.mark = len(self.qnx.out)
            self.qnx.type("\x01x")
            if self.qnx.returned(20) is None:
                self.fail("QEMU did not stop", self.qnx.since())
        else:
            sys.exit(f"{PAGE}: unknown comment <!-- {marker} -->")

    def walk(self):
        alone = ("qnx: ctrl-c", "wire: ctrl-c", "wire: lacks ", "bench: stop")
        marker = block = None
        step = ""
        for line in open(PAGE).read().splitlines():
            if block is not None:
                if line.startswith("```"):
                    if marker:
                        self.do(marker, block)
                    marker = block = None
                else:
                    block.append(line)
            elif line.startswith("```"):
                block = []
            elif line.startswith("<!-- ") and line.endswith(" -->"):
                marker = line[5:-4]
                if marker.startswith(alone):
                    self.do(marker, [])
                    marker = None
            elif line.startswith("## "):
                self.where = step = line[3:]
                print(f"\n{step}")
            elif line.startswith("### "):
                self.where = f"{step} › {line[4:]}"
                print(f"\n{self.where}")


started = time.time()
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
walk = Walk()
try:
    walk.walk()
finally:
    walk.qnx.type("\x01x")
    walk.wire.type("\x03")
minutes, seconds = divmod(int(time.time() - started), 60)
print(f"\n{walk.passed} checks passed, {len(walk.failed)} failed, in {minutes} min {seconds} s.")
for failure in walk.failed:
    print(f"  {failure}")
sys.exit(1 if walk.failed else 0)
