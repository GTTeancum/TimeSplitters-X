"""Finish a TimeSplitters-X hardware test and verify the debug shell."""

import argparse
import socket
import time


def expect(stream, code):
    line = stream.readline(4096)
    if not line.startswith(code + b"-"):
        raise RuntimeError(f"Unexpected XBDM response {line!r}")
    return line


def listing(monitor, stream, command):
    monitor.sendall(command + b"\r\n")
    expect(stream, b"202")
    names = set()
    for _ in range(128):
        line = stream.readline(4096)
        if line == b".\r\n":
            return names
        if not line:
            break
        if line.startswith(b'name="'):
            names.add(line.split(b'"')[1].lower())
    raise RuntimeError("Incomplete XBDM listing")


def debug_shell_ready(host):
    with socket.create_connection((host, 731), timeout=3) as monitor, monitor.makefile("rb") as stream:
        expect(stream, b"201")
        monitor.sendall(b"dmversion\r\n")
        expect(stream, b"200")
        return {b"xshell_new.exe", b"xbdm.dll"} <= listing(monitor, stream, b"modules")


def warm_after_test(host):
    with socket.create_connection((host, 731), timeout=5) as monitor, monitor.makefile("rb") as stream:
        expect(stream, b"201")
        names = listing(monitor, stream, b"xbeinfo running")
        if len(names) != 1 or not next(iter(names)).startswith(b"f:\\timesplitters-x\\"):
            raise RuntimeError(f"Unexpected running title {names!r}. No reboot sent.")
        monitor.sendall(b"reboot\r\n")
        # The monitor can disconnect before acknowledging the command.
        try:
            reply = stream.readline(4096)
        except (ConnectionResetError, TimeoutError):
            reply = b""
        if reply and not reply.startswith(b"200-"):
            raise RuntimeError(reply)
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        time.sleep(2)
        try:
            if debug_shell_ready(host):
                print("Verified XShell_new.exe and XBDM after warm reboot")
                return
        except (OSError, RuntimeError):
            pass
    raise RuntimeError("Debug shell unconfirmed. Stop testing.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host")
    parser.add_argument("action", choices=("check", "after-test"))
    args = parser.parse_args()
    if args.action == "after-test":
        warm_after_test(args.host)
    elif not debug_shell_ready(args.host):
        raise SystemExit("Debug shell unavailable. Stop testing.")
    else:
        print("Debug shell ready")
