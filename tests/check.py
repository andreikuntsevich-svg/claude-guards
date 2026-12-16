"""Offline smoke tests. Run via uv with Python 3.12. Does not launch Claude."""

import json
import os
import pty
import select
import signal
import socket
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUARD = ROOT / "claude-guard"
TEST_ID = str(uuid.uuid4())
FAKE = r"""
import json, os, socket, subprocess, sys, time, tty
from pathlib import Path

assert os.getpgrp() == os.getpid() == os.tcgetpgrp(0)
for key, value in json.loads(os.environ["EXPECTED_ENV"]).items():
    assert os.environ.get(key) == value, key
if os.environ.get("TEST_QUIT"):
    sys.exit(12)

# Simulate a user switching to a different transcript in the UI.
raw = sys.argv[sys.argv.index("--settings") + 1]
settings = json.loads(raw if raw.startswith("{") else Path(raw).read_text())
hook = settings["hooks"]["SessionStart"][0]["hooks"][0]
for sid in (sys.argv[2], os.environ["TEST_ID"]):
    subprocess.run([hook["command"], *hook["args"]], input=json.dumps({"session_id": sid}),
                   text=True, check=True, timeout=3)
tty.setraw(0)
os.write(1, b'\x1b[?1049h\x1b[?2026h\x1b[?25l\x1b[7mSTALE_CLAUDE_FRAME')
sock = socket.create_connection(("127.0.0.1", int(os.environ["PORT"])), timeout=2)
sock.sendall((json.dumps(sys.argv[1:]) + "\n").encode())
sock.recv(1)
# A child in the same process group keeps the socket open independently.
if os.fork() == 0:
    while True:
        time.sleep(1)
sock.sendall(b"ready\n")
while True:
    time.sleep(1)
"""


def expect(fd, pattern, seconds=5):
    buf = bytearray()
    deadline = time.monotonic() + seconds
    while pattern not in buf:
        if not select.select([fd], [], [], max(0, deadline - time.monotonic()))[0]:
            raise AssertionError((pattern, buf))
        try:
            block = os.read(fd, 16384)
        except OSError:
            block = b""
        assert block, (pattern, buf)
        buf.extend(block)
    return bytes(buf)


def launch(program, folder, server, *args, **extra):
    pid, fd = pty.fork()
    if not pid:
        os.chdir(folder)
        os.environ.update(
            # A private HOME keeps the user's own router list out of the tests.
            HOME=str(folder),
            PATH=str(folder) + ":/usr/bin:/bin",
            PORT=str(server.getsockname()[1]),
            TEST_ID=TEST_ID,
            TEST_EVENT=str(folder / "event"),
            **extra,
        )
        keys = [
            "CLAUDE_CODE_DISABLE_" + suffix
            for suffix in (
                "AGENT_VIEW",
                "BACKGROUND_TASKS",
                "CRON",
                "NONESSENTIAL_TRAFFIC",
            )
        ]
        for key in keys:
            os.environ.pop(key, None)
        if extra.get("TEST_QUIT"):
            for key in keys:
                os.environ[key] = "preserve-existing"
        os.environ["EXPECTED_ENV"] = json.dumps(
            {key: os.environ.get(key) for key in keys}
        )
        os.execv(program, [str(program), *args])
    return pid, fd


def accepted(server, fd):
    transcript = bytearray()
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        ready, _, _ = select.select([server, fd], [], [], 0.2)
        if fd in ready:
            try:
                data = os.read(fd, 8192)
            except OSError:
                break
            if not data:
                break
            transcript.extend(data)
        if server in ready:
            return server.accept()[0], bytes(transcript)
    raise AssertionError(("No test connection", transcript.decode(errors="replace")))


def connected(server, fd, resume=False):
    peer, previous = accepted(server, fd)
    if resume:
        assert b"\x1b[2J" in previous, previous
    peer.settimeout(4)
    line = peer.recv(32768)
    args = json.loads(line.decode())
    if resume:
        assert args[:2] == ["--resume", TEST_ID], args
        assert args[-1] == "Continue where you left off."
    else:
        assert args[0] == "--session-id" and str(uuid.UUID(args[1])) == args[1]
    peer.sendall(b"x")
    assert peer.recv(6) == b"ready\n"
    return peer


def event(folder, name):
    pending = folder / "pending"
    pending.write_text(name)
    pending.rename(folder / "event")
    for _ in range(120):
        if not (folder / "event").exists():
            return
        time.sleep(0.025)
    raise AssertionError(name)


def quiet(server, timeout=0.55):
    assert not select.select([server], [], [], timeout)[0], "unexpected restart"


def finished(pid, fd, expected):
    transcript = bytearray()
    for _ in range(250):
        if select.select([fd], [], [], 0)[0]:
            try:
                transcript.extend(os.read(fd, 16384))
            except OSError:
                pass
        ended, status = os.waitpid(pid, os.WNOHANG)
        if ended:
            assert os.waitstatus_to_exitcode(status) == expected, (status, transcript)
            return
        time.sleep(0.03)
    raise AssertionError(("guard failed to exit", transcript))


def run(folder, server, linux):
    fake = folder / "claude"
    fake.write_text("#!" + sys.executable + "\n" + FAKE)
    fake.chmod(0o700)
    simulator = folder / "simulate"
    if linux:
        flags = ["-DCG_SIMULATE", str(ROOT / "linux.c")]
    else:
        flags = [
            "-fobjc-arc",
            "-mmacosx-version-min=14.0",
            "-framework",
            "AppKit",
            "-framework",
            "CoreGraphics",
            "-framework",
            "IOKit",
            str(ROOT / "tests/simulate.m"),
        ]
    subprocess.run(
        ["cc", "-Wall", "-Wextra", "-Werror", *flags, "-o", str(simulator)], check=True
    )
    guard = simulator if linux else GUARD
    print("POSIX Linux supervisor (simulated logind)" if linux else "macOS supervisor")
    for args in (["--resume", "invalid"], ["-p"], ["--cloud"], ["--bg"], []):
        result = subprocess.run(
            [guard, *args],
            stdin=subprocess.DEVNULL,
            capture_output=True,
            check=False,
            env={**os.environ, "PATH": str(folder) + ":/usr/bin:/bin"},
            timeout=4,
        )
        assert result.returncode == 2, result
    print("OK invalid flags and noninteractive launches refused")

    pid, fd = launch(guard, folder, server, TEST_QUIT="yes")
    try:
        finished(pid, fd, 12)
    finally:
        os.close(fd)
    print("OK normal exit status preserved")

    pid, fd = launch(simulator, folder, server)
    try:
        client = connected(server, fd)
        for down, up in (
            ("lock", "unlock"),
            ("sleep", "wake"),
            ("close", "open"),
            ("display-off", "display-on"),
        ):
            event(folder, down)
            assert client.recv(1) == b"", "open socket after stop"
            client.close()
            view = expect(fd, b"Claude stopped. Waiting for unlock.")
            assert b"\x1b[?2026l" in view and b"\x1b[?1049l" in view
            assert b"\x1b[2J" in view and b"\x1b[3J" not in view
            os.write(fd, b"send\n")
            quiet(server)
            event(folder, up)
            prompt = expect(fd, b"send + Enter")
            assert (
                b'Send "Continue where you left off." to the saved session?' in prompt
            )
            quiet(server)
            if linux and down == "lock":
                os.write(fd, b"\n")
                expect(fd, b"Type send to confirm or press Enter to cancel.")
                quiet(server)
                os.write(fd, b"\n")
                expect(fd, b"send + Enter")
            os.write(fd, b"wrong\n")
            expect(fd, b"Type send or q, then press Enter.")
            quiet(server)
            os.write(fd, b"send\n")
            client = connected(server, fd, resume=True)
            print(
                f"OK {down} closes the shared socket, {up} stays quiet, manual send resumes exact UUID"
            )
        os.kill(pid, signal.SIGUSR1)
        assert client.recv(1) == b""
        client.close()
        expect(fd, b"send + Enter")
        os.write(fd, b"q\n")
        finished(pid, fd, 0)
        quiet(server)
        print("OK pause, quit without sending")
    finally:
        os.close(fd)

    routers = folder / ".config" / "claude-guard" / "networks"
    routers.parent.mkdir(parents=True)
    routers.write_text("02:00:5e:00:00:02 another office\n")
    pid, fd = launch(simulator, folder, server)
    try:
        expect(fd, b"not on the corporate network")
        finished(pid, fd, 1)
        quiet(server)
    finally:
        os.close(fd)
    print("OK launch refused away from the listed routers")
    routers.write_text("# office\n02:00:5e:00:00:01 office Wi-Fi\n")
    pid, fd = launch(simulator, folder, server)
    try:
        client = connected(server, fd)
        event(folder, "offnet")
        assert client.recv(1) == b"", "open socket after leaving the network"
        client.close()
        expect(fd, b"Claude stopped. Waiting for the corporate network.")
        os.write(fd, b"send\n")
        quiet(server)
        event(folder, "onnet")
        expect(fd, b"send + Enter")
        quiet(server)
        os.write(fd, b"send\n")
        client = connected(server, fd, resume=True)
        os.kill(pid, signal.SIGUSR1)
        assert client.recv(1) == b""
        client.close()
        expect(fd, b"send + Enter")
        os.write(fd, b"q\n")
        finished(pid, fd, 0)
    finally:
        os.close(fd)
    routers.unlink()
    print("OK leaving the network stops Claude, coming back waits for a manual send")

    if linux:
        pid, fd = launch(guard, folder, server)
        try:
            with connected(server, fd) as peer:
                event(folder, "lost")
                assert peer.recv(1) == b""
                finished(pid, fd, 1)
            quiet(server)
            print("OK loss of monitor closes session")
        finally:
            os.close(fd)

    link = folder / "test guard's link"
    link.symlink_to(guard)
    pid, fd = launch(link, folder, server, "--resume", TEST_ID)
    try:
        peer, _ = accepted(server, fd)
        peer.settimeout(4)
        args = json.loads(peer.recv(32768))
        assert args[:2] == ["--resume", TEST_ID] and len(args) == 4
        peer.sendall(b"x")
        assert peer.recv(6) == b"ready\n"
        os.kill(pid, signal.SIGUSR1)
        assert peer.recv(1) == b""
        peer.close()
        expect(fd, b"send + Enter")
        quiet(server)
        os.write(fd, b"send\n")
        with connected(server, fd, resume=True) as restarted:
            os.kill(pid, signal.SIGTERM)
            finished(pid, fd, 128 + signal.SIGTERM)
            assert restarted.recv(1) == b""
        print("OK symlink, explicit resume, manual restart and SIGTERM cleanup")
    finally:
        os.close(fd)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as build:
        binary = Path(build) / "portable"
        subprocess.run(
            [
                "cc",
                "-Wall",
                "-Wextra",
                "-Werror",
                str(ROOT / "tests/portable.c"),
                "-o",
                str(binary),
            ],
            check=True,
        )
        subprocess.run([binary], check=True)
    for is_linux in [False, True] if sys.platform == "darwin" else [True]:
        with tempfile.TemporaryDirectory() as work, socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen()
            listener.settimeout(6)
            run(Path(work), listener, is_linux)
