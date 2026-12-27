#!/usr/bin/env python3
"""Use the Wavora administrator protocol over a directly connected USB UART."""

import argparse
import fcntl
import getpass
import os
import re
import select
import sys
import termios
import time
import tty
import warnings


READY = b"Admin: ready for one confirmed USB frame."
ISSUING = ("create", "rotate", "recover")
KEY = re.compile(rb"[0-9a-f]{64}")


def current_key():
    with warnings.catch_warnings():
        warnings.simplefilter("error", getpass.GetPassWarning)
        value = getpass.getpass("Current access key: ")
    if not re.fullmatch(r"[0-9a-f]{64}", value):
        raise ValueError("Use the 64 lowercase hexadecimal characters of the generated access key.")
    return bytearray(value, "ascii")


def wipe(buffer):
    for i in range(len(buffer)):
        buffer[i] = 0


def write(fd, data, timeout=5):
    deadline = time.monotonic() + timeout
    with memoryview(data) as view:
        sent = 0
        while sent < len(view):
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([], [fd], [], remaining)[1]:
                raise TimeoutError
            try:
                sent += os.write(fd, view[sent:])
            except BlockingIOError:
                continue


class Responses:
    def __init__(self):
        self.pending = bytearray()
        self.lines = []

    def read(self, fd, timeout, prefix=b"Admin: "):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            while self.lines:
                line = self.lines.pop(0).strip()
                if line.startswith(prefix):
                    return line
            if not select.select([fd], [], [], max(0, deadline - time.monotonic()))[0]:
                break
            try:
                received = os.read(fd, 512)
            except BlockingIOError:
                continue
            if not received:
                raise OSError("USB serial connection closed.")
            self.pending.extend(received)
            *self.lines, suffix = self.pending.split(b"\n")
            self.pending = suffix if len(suffix) < 512 else bytearray()
        raise TimeoutError


def transact(port, operation, frame):
    fd = os.open(port, os.O_RDWR | os.O_NONBLOCK | os.O_NOCTTY)
    try:
        fcntl.ioctl(fd, termios.TIOCEXCL)
        original = termios.tcgetattr(fd)
        try:
            tty.setraw(fd)
            settings = termios.tcgetattr(fd)
            settings[4] = settings[5] = termios.B115200
            termios.tcsetattr(fd, termios.TCSANOW, settings)
            # Some USB-UART adapters reset the board when the port opens.
            time.sleep(2)
            termios.tcflush(fd, termios.TCIFLUSH)
            responses = Responses()
            write(fd, f"\nadmin {operation}\n".encode("ascii"))
            first = responses.read(fd, 8)
            if operation == "status" or first != READY:
                print(first.decode("ascii", "replace"))
                return first.startswith(b"Admin: status ") if operation == "status" else False
            write(fd, frame)
            reply = responses.read(fd, 15)
            print(reply.decode("ascii", "replace"))
            if operation in ISSUING and reply == b"Admin: credentials saved (valid).":
                prefix = b"Admin receipt: "
                receipt = responses.read(fd, 3, prefix)[len(prefix):]
                if not KEY.fullmatch(receipt):
                    raise ValueError("Invalid issuance receipt; check status and recover over USB if necessary.")
                print("Save these credentials in Apple Passwords now; they cannot be retrieved again.")
                print("Username: admin")
                print(f"Access key: {receipt.decode('ascii')}")
                del receipt
            try:
                print(responses.read(fd, 1, b"Admin work: ").decode("ascii", "replace"))
            except TimeoutError:
                pass
            return reply.startswith((b"Admin: credentials saved ", b"Admin: credentials verified "))
        finally:
            termios.tcsetattr(fd, termios.TCSANOW, original)
    finally:
        os.close(fd)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="local USB UART device, e.g. /dev/cu.usbserial-…")
    parser.add_argument("operation", choices=("status", "create", "verify", "rotate", "recover"))
    args = parser.parse_args()
    frame = bytearray()
    current = bytearray()
    try:
        if args.operation != "status":
            if not sys.stdin.isatty() or not sys.stdout.isatty():
                raise ValueError("Use an interactive local terminal without output logging or redirection.")
            if args.operation in ("verify", "rotate"):
                current = current_key()
            prompt = ("Replace the current record without its key over physical USB?"
                      if args.operation == "recover" else f"Confirm USB {args.operation}?")
            if input(f"{prompt} Type CONFIRM: ") != "CONFIRM":
                return 1
            frame.extend(b"CONFIRM")
            if current:
                frame.extend(b"\t")
                frame.extend(current)
            frame.extend(b"\n")
        return 0 if transact(args.port, args.operation, frame) else 1
    except TimeoutError:
        print("USB response timed out. Check status and recover if the issued key was lost; do not replay automatically.",
              file=sys.stderr)
    except (OSError, EOFError, KeyboardInterrupt, getpass.GetPassWarning):
        print("USB operation stopped. Check the port and use an interactive local terminal.", file=sys.stderr)
    except ValueError as error:
        print(error, file=sys.stderr)
    finally:
        for buffer in (frame, current):
            wipe(buffer)
    return 1


if __name__ == "__main__":
    sys.exit(main())
