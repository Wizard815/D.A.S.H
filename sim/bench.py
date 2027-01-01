#!/usr/bin/env python3
"""The simulator page, plus a real ESP32 and Android phone when plugged in.

Run it on the computer the USB cables go into. The emulated boards are shown
if they are built (make deps, make). A phone shows up by itself once adb
sees it. A serial board is only opened when you press Connect (or name it
with --serial), and never while another program has it, so the bench stays
off a board that does another job. With --remote it also shows the boards of
a bench on another computer: that is how one station page reaches a board
plugged into any server. Python's standard library only (adb for phones).
See README.md.
"""
import argparse
import fcntl
import fnmatch
import glob
import json
import os
import re
import secrets
import select
import stat
import struct
import subprocess
import termios
import threading
import time
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer

import server

PORTS = ("/dev/serial/by-id/*", "/dev/ttyUSB*", "/dev/ttyACM*")
ADB = os.environ.get("ADB", "adb")
KEYS = {"back": "4", "home": "3", "recents": "187", "wake": "224"}


def find_ports(patterns=PORTS):
    """Serial ports by their steady name, each device once."""
    found, seen = [], set()
    for pattern in patterns:
        for path in sorted(glob.glob(pattern)):
            real = os.path.realpath(path)
            if real not in seen:
                seen.add(real)
                found.append(path)
    return found


def held_devices():
    """Device numbers of the character devices other processes have open.

    By number, not path: another container may call the same port something
    else. Sees this user's processes; root with the host's processes sees all.
    """
    held, me = set(), str(os.getpid())
    for fd in glob.glob("/proc/[0-9]*/fd/*"):
        if fd.split("/")[2] == me:
            continue
        try:
            info = os.stat(fd)
        except OSError:
            continue
        if stat.S_ISCHR(info.st_mode):
            held.add(info.st_rdev)
    return held


def device_number(path):
    try:
        return os.stat(path).st_rdev
    except OSError:
        return None


def skipped(path, patterns):
    """True if any of the port's names matches a pattern to leave alone."""
    real = os.path.realpath(path)
    names = {path, real}
    for alias in glob.glob("/dev/serial/by-*/*"):
        if os.path.realpath(alias) == real:
            names.add(alias)
    return any(fnmatch.fnmatch(n, p) for n in names for p in patterns)


class Serial:
    """A real board's serial port: its log, lines to it, and reset."""
    kind, name, width, height = "serial", "esp", 0, 0

    def __init__(self, path, log, baud=115200):
        self.path, self.log = path, log
        self.title = "Real ESP32 (" + os.path.basename(path)[:60] + ")"
        if device_number(path) in held_devices():
            raise RuntimeError("another program has this port open")
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.flock(self.fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            a = termios.tcgetattr(self.fd)
            speed = getattr(termios, f"B{baud}")
            a[0] = a[1] = a[3] = 0                               # raw: no changes to the bytes
            a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # and no HUPCL
            a[4] = a[5] = speed
            termios.tcsetattr(self.fd, termios.TCSANOW, a)
        except (OSError, termios.error) as e:
            os.close(self.fd)
            raise RuntimeError(f"could not set up {path}: {e}")
        self.alive = True
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()

    def read(self):
        buf = b""
        while self.alive:
            try:
                if not select.select([self.fd], [], [], 0.2)[0]:
                    continue
                data = os.read(self.fd, 4096)
            except BlockingIOError:
                continue
            except (OSError, ValueError):
                data = b""
            if not data:  # unplugged
                break
            buf += data
            *lines, buf = buf.split(b"\n")
            if len(buf) > 600:
                lines, buf = lines + [buf], b""
            for line in lines:
                self.log.add(self.name, "board", line.decode("utf-8", "replace").rstrip())
        self.alive = False

    def command(self, line):
        if "\n" in line or "\r" in line:
            raise ValueError("one line only")
        os.write(self.fd, line.encode() + b"\n")
        return True

    def restart(self):
        """The reset that flashing tools use: pull EN low, keep IO0 high."""
        def lines(request, bit):
            fcntl.ioctl(self.fd, request, struct.pack("I", bit))
        try:
            lines(termios.TIOCMBIC, termios.TIOCM_DTR)
            lines(termios.TIOCMBIS, termios.TIOCM_RTS)
            time.sleep(0.1)
            lines(termios.TIOCMBIC, termios.TIOCM_RTS)
        except OSError as e:
            raise RuntimeError(f"this port can't reset the board: {e}")

    def screen(self):
        raise RuntimeError("a real board's display can't be read over USB")

    def gesture(self, *args):
        raise RuntimeError("touch the real board itself")

    def stop(self):
        if self.fd is None:
            return
        self.alive = False
        self.reader.join(2)
        os.close(self.fd)
        self.fd = None


def adb(*args, timeout=15):
    try:
        p = subprocess.run([ADB, *args], capture_output=True, timeout=timeout)
    except FileNotFoundError:
        raise RuntimeError("adb isn't installed")
    except subprocess.TimeoutExpired:
        raise RuntimeError("the phone did not answer")
    if p.returncode:
        raise RuntimeError(p.stderr.decode("utf-8", "replace").strip()[:200] or "adb failed")
    return p.stdout


def phones():
    """[(serial, state)], real phones before Android emulators."""
    rows = [line.split() for line in adb("devices").decode("utf-8", "replace").splitlines()[1:]]
    found = [(r[0], r[1]) for r in rows if len(r) >= 2]
    return sorted(found, key=lambda d: d[0].startswith("emulator-"))


def png_size(data):
    if not data.startswith(b"\x89PNG") or len(data) < 24:
        raise RuntimeError("the phone gave no picture")
    return struct.unpack(">II", data[16:24])


class Phone:
    kind, name = "phone", "phone"

    def __init__(self, serial, log):
        self.serial, self.log = serial, log
        self.title = ("Android emulator (" if serial.startswith("emulator-") else "Real phone (") + serial + ")"
        self.hand = threading.Lock()
        self.width = self.height = 0
        self.screen()

    def run(self, *args):
        return adb("-s", self.serial, *args)

    def screen(self):
        png = self.run("exec-out", "screencap", "-p")
        self.width, self.height = png_size(png)  # follows the phone when it turns
        return png

    def point(self, x, y):
        x, y = int(x), int(y)
        if not (0 <= x < self.width and 0 <= y < self.height):
            raise ValueError(f"outside the {self.width} x {self.height} screen")
        return str(x), str(y)

    def gesture(self, x1, y1, x2, y2, ms):
        a, b = self.point(x1, y1), self.point(x2, y2)
        ms = max(120, min(int(ms), 3000))
        with self.hand:
            if a == b and ms < 500:
                self.run("shell", "input", "tap", *a)
            else:
                self.run("shell", "input", "swipe", *a, *b, str(ms))

    def command(self, line):
        # A fixed list: nothing typed on the page reaches the phone's shell.
        if line in KEYS:
            self.run("shell", "input", "keyevent", KEYS[line])
        elif line == "errors":
            for text in self.run("logcat", "-d", "-t", "40", "*:E").decode("utf-8", "replace").splitlines():
                self.log.add(self.name, "board", text)
        else:
            return False
        return True

    def restart(self):
        raise RuntimeError("restart the phone by hand")

    def stop(self):
        pass


class RemoteBoard:
    """A board on another computer's bench, worked through that bench."""

    def __init__(self, host, info):
        self.host, self.far = host, info["name"]
        self.kind = info["kind"]
        self.name = f"{host.name}-{self.far}"
        self.title = f"{info['title']} on {host.name}"
        self.width, self.height = int(info["width"]), int(info["height"])

    def act(self, what, **body):
        return self.host.request(f"b/{self.far}/{what}", body)

    def screen(self):
        return self.host.request(f"b/{self.far}/screen.png")

    def gesture(self, x1, y1, x2, y2, ms):
        if (int(x1), int(y1)) != (int(x2), int(y2)):
            self.act("swipe", x1=int(x1), y1=int(y1), x2=int(x2), y2=int(y2))
        else:
            self.act("hold" if ms >= 500 else "tap", x=int(x1), y=int(y1))

    def command(self, line):
        self.act("cmd", line=line)
        return True

    def restart(self):
        self.act("restart")

    def stop(self):
        pass


class Host:
    """Another computer's bench (name=http://address:port)."""

    def __init__(self, name, url, key):
        if not re.fullmatch(r"[a-z0-9_]{1,24}", name) or not url.startswith(("http://", "https://")):
            raise ValueError(f"write a remote as name=http://address:port, not {name}={url}")
        self.name, self.url, self.key = name, url.rstrip("/"), key
        self.boards, self.ports, self.seen = [], [], 0

    def request(self, path, body=None, timeout=20):
        headers = {"Content-Type": "application/json", "Authorization": "Bearer " + self.key}
        data = None if body is None else json.dumps(body).encode()
        try:
            with urllib.request.urlopen(urllib.request.Request(f"{self.url}/{path}", data, headers),
                                        timeout=timeout) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code == 401:
                raise RuntimeError(f"{self.name} refused the key (BENCH_REMOTE_KEY)")
            try:
                why = json.loads(e.read())["error"]
            except (ValueError, KeyError):
                why = f"error {e.code}"
            raise RuntimeError(f"{self.name}: {why}")
        except OSError:
            raise RuntimeError(f"{self.name} isn't answering")

    def refresh(self, log):
        try:
            far = json.loads(self.request("boards", timeout=5))
            # Its emulated boards are left out: this page has its own.
            self.boards = [RemoteBoard(self, b) for b in far if b["kind"] in ("serial", "phone")]
            self.ports = json.loads(self.request("ports", timeout=5))
            for e in json.loads(self.request(f"events?after={self.seen}", timeout=5)):
                self.seen = e["n"]
                if e["who"] in ("board", "bench"):  # what you and the model did is logged here
                    log.add(f"{self.name}-{e['board']}", e["who"], e["text"])
        except (RuntimeError, ValueError, KeyError, TypeError):
            self.boards, self.ports, self.seen = [], [], 0
            raise


class Bench:
    def __init__(self, log, sims, patterns=PORTS, serial="", phone="", baud=115200,
                 skip=(), hosts=(), usb=True):
        self.log, self.sims, self.patterns, self.baud = log, sims, patterns, baud
        self.skip, self.hosts, self.usb = list(skip), list(hosts), usb
        self.host_said = {}
        self.wanted, self.only_phone = serial, phone
        self.esp = self.phone = None
        self.said = ""
        self.lock = threading.Lock()
        self.boards = dict(sims)

    def note(self, text):
        if text != self.said:
            self.said = text
            if text:
                self.log.add("bench", "bench", text)

    def refresh(self):
        """Picks up what was plugged in or pulled out."""
        for host in self.hosts:  # outside the lock: one that is off is slow
            try:
                host.refresh(self.log)
                self.host_said[host.name] = ""
            except (RuntimeError, ValueError, KeyError, TypeError) as e:
                if self.host_said.get(host.name) != str(e):
                    self.host_said[host.name] = str(e)
                    self.log.add("bench", "bench", str(e))
        with self.lock:
            if self.esp and (not self.esp.alive or not os.path.exists(self.esp.path)):
                self.log.add("bench", "bench", "the serial board went away")
                self.esp.stop()
                self.esp = None
            if not self.esp and self.wanted and os.path.exists(self.wanted) and not skipped(self.wanted, self.skip):
                try:
                    self.esp = Serial(self.wanted, self.log, self.baud)
                    self.log.add("bench", "bench", "connected to " + self.wanted)
                except (OSError, RuntimeError) as e:
                    self.note(str(e))
            if self.usb:
                self.find_phone()
            self.publish()

    def find_phone(self):
        try:
            found = [d for d in phones() if not self.only_phone or d[0] == self.only_phone]
            ready = [serial for serial, state in found if state == "device"]
            if self.phone and self.phone.serial == (ready[0] if ready else None):
                return
            self.phone = Phone(ready[0], self.log) if ready else None
            if not ready and any(state == "unauthorized" for _, state in found):
                self.note("the phone is plugged in: accept the USB debugging question on its screen")
            else:
                self.note("")
        except RuntimeError as e:
            self.phone = None
            self.note(str(e))

    def publish(self):
        boards = dict(self.sims)
        for real in [self.esp, self.phone] + [b for h in self.hosts for b in h.boards]:
            if real:
                boards[real.name] = real
        self.boards = boards  # swapped whole, so requests never see half a list

    def own_ports(self):
        if not self.usb:
            return []
        return [p for p in find_ports(self.patterns) if not skipped(p, self.skip)]

    def ports(self):
        here = self.esp.path if self.esp else ""
        held = held_devices()
        found = [{"port": p, "label": os.path.basename(p)[:60], "connected": p == here,
                  "busy": p != here and device_number(p) in held} for p in self.own_ports()]
        for h in self.hosts:
            found += [{**p, "port": f"{h.name}|{p['port']}", "label": f"{p['label']} on {h.name}"}
                      for p in h.ports]
        return found

    def far_port(self, what, port):
        """Passes a Connect or Disconnect on to the bench that has the port."""
        name, _, path = port.partition("|")
        for h in self.hosts:
            if h.name == name and path:
                h.request(what, {"port": path})
                h.refresh(self.log)
                with self.lock:
                    self.publish()
                return True
        return False

    def connect(self, port):
        if self.far_port("connect", port):
            return
        if port not in self.own_ports():
            raise ValueError("no such serial port")
        with self.lock:
            if self.esp:
                self.esp.stop()
                self.esp = None
            self.wanted = ""
            self.publish()
            self.esp = Serial(port, self.log, self.baud)
            self.wanted = port  # comes back by itself after a replug
            self.publish()

    def disconnect(self, port):
        if self.far_port("disconnect", port):
            return
        with self.lock:
            if not self.esp or self.esp.path != port:
                raise ValueError("not connected to that port")
            self.esp.stop()
            self.esp, self.wanted = None, ""
            self.publish()

    def close(self):
        with self.lock:
            for b in list(self.sims.values()) + [b for b in (self.esp,) if b]:
                b.stop()


def sim_boards(log, sketch):
    """The emulated boards that are built; none is fine."""
    names = ["sketch"] if sketch else ["dash", "watch"]
    if not all(os.path.exists(os.path.join(server.HERE, "build", n)) for n in names):
        log.add("bench", "bench", "no emulator built (make deps, make), so only real devices show")
        return log, {}
    sim = server.Sim(sketch)
    return sim.log, sim.boards


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1", help="0.0.0.0 lets the LAN in (plain http)")
    ap.add_argument("--port", type=int, default=8091)
    ap.add_argument("--sketch", action="store_true", help="emulate build/sketch instead of D.A.S.H and the watch")
    ap.add_argument("--serial", default="", help="connect to this port whenever it is there (/dev/serial/by-id/...)")
    ap.add_argument("--phone", default="", help="only this adb serial")
    ap.add_argument("--baud", type=int, default=115200, choices=[9600, 57600, 115200, 230400, 460800, 921600])
    ap.add_argument("--no-sim", action="store_true", help="only real devices (a USB helper on a server)")
    ap.add_argument("--no-usb", action="store_true", help="no local devices (a station page)")
    ap.add_argument("--remote", action="append", default=[], metavar="NAME=URL",
                    help="another computer's bench; also BENCH_REMOTES, comma separated")
    ap.add_argument("--skip", action="append", default=[], metavar="PATTERN",
                    help="never list this port, such as '*1a86*'; also BENCH_SKIP, comma separated")
    args = ap.parse_args()
    listed = lambda name: [v.strip() for v in os.environ.get(name, "").split(",") if v.strip()]
    remote_key = os.environ.get("BENCH_REMOTE_KEY", "")
    try:
        hosts = [Host(*r.partition("=")[::2], remote_key) for r in args.remote + listed("BENCH_REMOTES")]
    except ValueError as e:
        raise SystemExit(str(e))
    if hosts and not remote_key:
        raise SystemExit("set BENCH_REMOTE_KEY to the other bench's BENCH_KEY")
    key = os.environ.get("BENCH_KEY", "")
    if key and len(key) < 12:
        raise SystemExit("BENCH_KEY needs 12 characters or more")
    if not key:
        key = secrets.token_urlsafe(18)
        print(f"password for this run (any user name): {key}\nset BENCH_KEY to keep one", flush=True)
    log, sims = (server.Log(), {}) if args.no_sim else sim_boards(server.Log(), args.sketch)
    bench = Bench(log, sims, serial=args.serial, phone=args.phone, baud=args.baud,
                  skip=args.skip + listed("BENCH_SKIP"), hosts=hosts, usb=not args.no_usb)

    def watch():
        while True:
            try:
                bench.refresh()
            except Exception as e:  # keep looking, whatever one device did
                bench.note(f"looking for devices failed: {e}")
            time.sleep(2)

    threading.Thread(target=watch, daemon=True).start()
    httpd = ThreadingHTTPServer((args.host, args.port), server.make_handler(bench, key))
    print(f"bench on http://{args.host}:{args.port}/", flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        bench.close()


if __name__ == "__main__":
    main()
