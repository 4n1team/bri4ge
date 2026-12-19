#!/usr/bin/env python3
"""BRIΔGE - control a Symbian phone from your computer.

Python 3.8+, standard library only. Windows, Linux, macOS.
Copyright (C) 2026 BRIΔGE authors. GPL-3.0-or-later, see LICENSE.
"""
import argparse
import base64
import getpass
import hashlib
import hmac
import json
import os
import posixpath
import socket
import sys
import time

PORT = 7788
CHUNK = 256 * 1024
CONFIG = os.path.join(os.path.expanduser("~"), ".bri4ge.json")


class BridgeError(Exception):
    pass


class Phone:
    """One logged-in connection. `call` returns (data_lines, ok_text)."""

    def __init__(self, host, password, port=PORT, timeout=30):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.reader = self.sock.makefile("rb")
        greeting = self._line().split()
        if len(greeting) != 3 or greeting[0] != "BRI4GE":
            raise BridgeError("this is not a BRIΔGE: " + " ".join(greeting))
        answer = hmac.new(password.encode(), greeting[2].encode(), hashlib.sha1).hexdigest()
        self.call("auth", answer)

    def _line(self):
        line = self.reader.readline()
        if not line.endswith(b"\n"):
            raise BridgeError("the phone closed the connection")
        return line.rstrip(b"\r\n").decode("utf-8", "replace")

    def call(self, *fields, timeout=30):
        fields = [str(f) for f in fields]
        if any("\t" in f or "\n" in f for f in fields):
            raise BridgeError("arguments cannot contain tabs or newlines")
        self.sock.settimeout(timeout)
        self.sock.sendall(("\t".join(fields) + "\n").encode())
        data = []
        while True:
            line = self._line()
            if line.startswith("= "):
                data.append(line[2:])
            elif line == "OK" or line.startswith("OK "):
                return data, line[3:]
            elif line.startswith("ERR "):
                raise BridgeError(line[4:])
            else:
                raise BridgeError("unexpected answer: " + line[:80])

    def read(self, remote, offset=0):
        """Yield the file from offset to its current end."""
        while True:
            _, text = self.call("read", remote, offset, CHUNK)
            size, _, payload = text.partition(" ")
            block = base64.b64decode(payload)
            if block:
                yield block
            offset += len(block)
            if not block or offset >= int(size):
                return

    def pull(self, remote, local):
        part = local + ".part"
        with open(part, "wb") as out:
            for block in self.read(remote):
                out.write(block)
        os.replace(part, local)

    def push(self, local, remote):
        offset = 0
        with open(local, "rb") as source:
            while True:
                block = source.read(CHUNK)
                if not block and offset:
                    return offset
                self.call("write", remote, offset, base64.b64encode(block).decode(), timeout=60)
                offset += len(block)
                if not block:
                    return offset

    def screenshot(self, local):
        _, text = self.call("shot", timeout=60)
        size, _, payload = text.partition(" ")
        png = base64.b64decode(payload)
        if len(png) != int(size):
            raise BridgeError("screenshot arrived incomplete")
        with open(local, "wb") as out:
            out.write(png)


def load_config():
    try:
        with open(CONFIG, encoding="utf-8") as source:
            return json.load(source)
    except FileNotFoundError:
        return {}
    except ValueError:
        raise BridgeError(CONFIG + " is damaged, run: bri4ge.py setup HOST")


def save_config(host):
    password = getpass.getpass("Password set on the phone: ")
    fd = os.open(CONFIG, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as out:
        json.dump({"host": host, "password": password}, out)
    print("saved to " + CONFIG)


def connect():
    config = load_config()
    host = os.environ.get("BRI4GE_HOST") or config.get("host")
    password = os.environ.get("BRI4GE_PASSWORD") or config.get("password")
    if not host or not password:
        raise BridgeError("not set up yet, run: bri4ge.py setup PHONE_IP")
    return Phone(host, password, int(os.environ.get("BRI4GE_PORT", PORT)))


def follow(phone, remote, start_bytes, keep_going):
    """Print the end of a text log, like tail -f."""
    _, text = phone.call("read", remote, 0, 0)
    offset = max(0, int(text.split()[0]) - start_bytes)
    while True:
        for block in phone.read(remote, offset):
            offset += len(block)
            sys.stdout.buffer.write(block)
        sys.stdout.flush()
        if not keep_going:
            return
        time.sleep(1)
        _, text = phone.call("read", remote, 0, 0)
        if int(text.split()[0]) < offset:       # the log was rotated
            offset = 0


def parser():
    p = argparse.ArgumentParser(prog="bri4ge.py", description="Control a Symbian phone with BRIΔGE.")
    sub = p.add_subparsers(dest="command", required=True, metavar="COMMAND")

    def add(name, help_text, *args):
        s = sub.add_parser(name, help=help_text)
        for arg, options in args:
            s.add_argument(arg, **options)

    num = {"type": int}
    add("setup", "remember the phone address and password", ("host", {}))
    add("ping", "check that the phone answers")
    add("info", "battery, memory, drives, screen size")
    add("ls", "list a folder, e.g. ls E:/", ("remote", {}))
    add("push", "copy a file to the phone", ("local", {}), ("remote", {}))
    add("pull", "copy a file from the phone", ("remote", {}), ("local", {"nargs": "?"}))
    add("rm", "delete one file on the phone", ("remote", {}))
    add("mkdir", "create a folder on the phone", ("remote", {}))
    add("log", "print the end of a log file", ("remote", {}),
        ("-f", {"action": "store_true", "dest": "follow", "help": "keep printing new lines"}))
    add("install", "upload a .sis and install it silently", ("sis", {}))
    add("uninstall", "remove a package by its UID", ("uid", {}))
    add("apps", "list applications with their UIDs")
    add("launch", "start an application", ("uid", {}))
    add("ps", "list processes")
    add("kill", "kill a process by id", ("pid", num))
    add("key", "press a key: up down left right ok lsk rsk menu call end enter back volup voldown or a scan code",
        ("name", {}), ("ms", {"type": int, "nargs": "?", "default": 80}))
    add("tap", "touch the screen", ("x", num), ("y", num))
    add("swipe", "drag across the screen", ("x1", num), ("y1", num), ("x2", num), ("y2", num),
        ("ms", {"type": int, "nargs": "?", "default": 300}))
    add("shot", "save a screenshot as PNG", ("local", {"nargs": "?", "default": "screen.png"}))
    add("awake", "keep the screen and Wi-Fi awake", ("state", {"choices": ["on", "off"]}))
    return p


def run(a):
    if a.command == "setup":
        save_config(a.host)
        return
    phone = connect()
    c = a.command
    if c == "push":
        print("%d bytes" % phone.push(a.local, a.remote))
    elif c == "pull":
        local = a.local or posixpath.basename(a.remote.replace("\\", "/"))
        phone.pull(a.remote, local)
        print(local)
    elif c == "log":
        follow(phone, a.remote, 4096, a.follow)
    elif c == "shot":
        phone.screenshot(a.local)
        print(a.local)
    elif c == "install":
        # The bridge's private folder: other apps cannot swap the file.
        remote = "C:/private/e0d8b21d/install-%s.sis" % os.urandom(4).hex()
        try:
            phone.push(a.sis, remote)
            print(phone.call("install", remote, timeout=320)[1])
        finally:
            try:
                phone.call("rm", remote)
            except (BridgeError, OSError):
                pass            # do not hide the real error
    else:
        args = {"ls": lambda: [a.remote], "rm": lambda: [a.remote], "mkdir": lambda: [a.remote],
                "uninstall": lambda: [a.uid], "launch": lambda: [a.uid], "kill": lambda: [a.pid],
                "key": lambda: [a.name, a.ms], "tap": lambda: [a.x, a.y],
                "swipe": lambda: [a.x1, a.y1, a.x2, a.y2, a.ms], "awake": lambda: [a.state]}
        data, text = phone.call(c, *args.get(c, list)(), timeout=320 if c == "uninstall" else 60)
        for line in data:
            print(line)
        if not data:
            print(text or "ok")


def main():
    # Windows consoles and pipes may not be UTF-8.
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")
    try:
        run(parser().parse_args())
    except KeyboardInterrupt:
        return 130
    except (BridgeError, OSError) as error:
        print("error: %s" % error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
