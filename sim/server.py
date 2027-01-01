#!/usr/bin/env python3
"""One page where a person and a model use the same simulated boards.

Runs build/dash and build/watch, and serves their screens. Everything is on
this computer: see README.md. Python's standard library only.
"""
import argparse
import base64
import hmac
import json
import os
import select
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import zlib
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))


class Log:
    """What happened on the boards, who did what, and the chat."""

    def __init__(self):
        self.lock = threading.Lock()
        self.items = deque(maxlen=500)
        self.n = 0

    def add(self, board, who, text):
        with self.lock:
            self.n += 1
            self.items.append({"n": self.n, "board": board, "who": who, "text": text[:600], "at": int(time.time())})

    def after(self, n):
        with self.lock:
            return [i for i in self.items if i["n"] > n]


def png(width, height, rgb565):
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for (v,) in struct.iter_unpack(">H", rgb565[y * width * 2:(y + 1) * width * 2]):
            r, g, b = v >> 11, (v >> 5) & 63, v & 31
            rows += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    head = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b"")


class Board:
    kind = "sim"

    def __init__(self, name, title, width, height, log, env):
        self.name, self.title, self.width, self.height = name, title, width, height
        self.log, self.env = log, env
        self.io = threading.Lock()     # the pipe
        self.hand = threading.Lock()   # one gesture at a time
        self.proc = None
        self.start()

    def start(self):
        exe = os.path.join(HERE, "build", self.name)
        self.proc = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, env=self.env)
        threading.Thread(target=self.read_log, args=(self.proc,), daemon=True).start()

    def read_log(self, proc):
        for line in proc.stderr:
            text = line.decode("utf-8", "replace").rstrip()
            self.log.add(self.name, "board", text)
            self.fake_phone(proc, text)

    def fake_phone(self, proc, text):
        """Answers the watch's call buttons the way a phone would."""
        if not text.startswith("to phone: ") or '"t":"call"' not in text:
            return
        state = "end" if '"do":"decline"' in text else "active" if ('"do":"answer"' in text or '"do":"loud"' in text) else None
        if state and proc is self.proc:
            try:
                self.send('phone {"m":"phone","t":"call","state":"%s","who":"Alex"}' % state)
            except (RuntimeError, OSError):
                pass

    def restart(self):
        with self.io:
            self.stop()
            self.start()

    def stop(self):
        self.proc.kill()
        self.proc.wait()

    def send(self, line):
        if "\n" in line or "\r" in line:
            raise ValueError("one line only")
        with self.io:
            if self.proc.poll() is not None:
                raise RuntimeError("the board stopped; press Restart")
            self.proc.stdin.write(line.encode() + b"\n")
            self.proc.stdin.flush()

    def screen(self):
        with self.io:
            if self.proc.poll() is not None:
                raise RuntimeError("the board stopped; press Restart")
            self.proc.stdin.write(b"frame\n")
            self.proc.stdin.flush()
            # A sketch whose loop never returns or delays can't answer.
            if not select.select([self.proc.stdout], [], [], 5)[0]:
                self.stop()
                self.start()
                raise RuntimeError("no picture for 5 seconds (does loop() return or delay?); restarted")
            head = self.proc.stdout.readline().split()
            if len(head) != 3 or head[0] != b"FRAME":
                raise RuntimeError("the board gave no picture")
            w, h = int(head[1]), int(head[2])
            data = self.proc.stdout.read(w * h * 2)
        return png(w, h, data)

    def command(self, line):
        """A line typed into the board's own commands (see COMMANDS)."""
        word, _, rest = line.partition(" ")
        allowed = COMMANDS[self.name]
        if word not in allowed or (allowed[word] and rest not in allowed[word]):
            return False
        self.send(line)
        return True

    def point(self, x, y):
        x, y = int(x), int(y)
        if not (0 <= x < self.width and 0 <= y < self.height):
            raise ValueError(f"outside the {self.width} x {self.height} screen")
        return x, y

    def gesture(self, x1, y1, x2, y2, ms):
        """A finger: down, moved in steps to the end, held, lifted."""
        x1, y1 = self.point(x1, y1)
        x2, y2 = self.point(x2, y2)
        ms = max(120, min(int(ms), 3000))
        with self.hand:
            steps = 8 if (x1, y1) != (x2, y2) else 1
            for i in range(steps + 1):
                self.send(f"touch {x1 + (x2 - x1) * i // steps} {y1 + (y2 - y1) * i // steps}")
                time.sleep(ms / 1000 / (steps + 1))
            self.send("up")
            time.sleep(0.15)


# Typed into a board's own commands: which first words each board takes.
COMMANDS = {
    "dash": {"wifi": ("home", "truck", "off"), "boot": ("0", "1"), "espnow": None, "pair": None, "battery": None},
    "watch": {"phone": None, "pair": None, "battery": None},
    "sketch": {"boot": ("0", "1")},
}


class Sim:
    def __init__(self, sketch=False):
        self.log = Log()
        self.sd = tempfile.mkdtemp(prefix="dash-sd-")
        shutil.copytree(os.path.join(HERE, "dash", "sdcard"), self.sd, dirs_exist_ok=True)
        env = {"PATH": os.environ.get("PATH", ""), "DASH_SIM_SD": self.sd,
               "DASH_SIM_FIXTURES": os.path.join(HERE, "dash", "fixtures")}
        if sketch:
            self.boards = {"sketch": Board("sketch", "Your sketch (ESP32, 320 x 480 screen)", 320, 480, self.log, env)}
            return
        self.boards = {
            "dash": Board("dash", "D.A.S.H (ESP32, 4.0\" 320 x 480)", 320, 480, self.log, env),
            "watch": Board("watch", "Watch (ESP32-S3, 410 x 502)", 410, 502, self.log, env),
        }

    def close(self):
        for b in self.boards.values():
            b.stop()


def make_handler(sim, key=""):
    """key: if set, every request needs it (browser password or Bearer)."""

    def right_key(header):
        kind, _, value = header.partition(" ")
        if kind == "Basic":
            try:
                value = base64.b64decode(value).decode().partition(":")[2]
            except ValueError:
                return False
        elif kind != "Bearer":
            return False
        return hmac.compare_digest(value.encode(), key.encode())

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, code, body, kind="application/json"):
            if not isinstance(body, bytes):
                body = json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            self.wfile.write(body)

        def locked_out(self):
            if not key or right_key(self.headers.get("Authorization", "")):
                return False
            body = b'{"error": "this page needs the key"}'
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="board bench"')
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return True

        def board(self, name):
            b = sim.boards.get(name)
            if not b:
                raise KeyError(name)
            return b

        def do_GET(self):
            if self.locked_out():
                return
            url = urlsplit(self.path)
            parts = url.path.strip("/").split("/")
            try:
                if url.path == "/":
                    with open(os.path.join(HERE, "page.html"), "rb") as f:
                        return self.reply(200, f.read(), "text/html; charset=utf-8")
                if url.path == "/boards":
                    return self.reply(200, [{"name": b.name, "title": b.title, "width": b.width, "height": b.height,
                                             "kind": b.kind} for b in sim.boards.values()])
                if url.path == "/ports" and hasattr(sim, "ports"):
                    return self.reply(200, sim.ports())
                if url.path == "/events":
                    after = int(parse_qs(url.query).get("after", ["0"])[0])
                    return self.reply(200, sim.log.after(after))
                if len(parts) == 3 and parts[0] == "b" and parts[2] == "screen.png":
                    return self.reply(200, self.board(parts[1]).screen(), "image/png")
                self.reply(404, {"error": "no such page"})
            except KeyError:
                self.reply(404, {"error": "no such board"})
            except (ValueError, RuntimeError, OSError) as e:
                self.reply(409, {"error": str(e)})

        def do_POST(self):
            if self.locked_out():
                return
            # JSON only, so another website can't post here with a plain form.
            if not self.headers.get("Content-Type", "").startswith("application/json"):
                return self.reply(415, {"error": "send application/json"})
            parts = urlsplit(self.path).path.strip("/").split("/")
            try:
                n = int(self.headers.get("Content-Length", "0"))
                if not 0 <= n <= 4096:
                    return self.reply(413, {"error": "too big"})
                body = json.loads(self.rfile.read(n) or b"{}")
                if parts in (["connect"], ["disconnect"]) and hasattr(sim, "ports"):
                    getattr(sim, parts[0])(str(body["port"]))
                    return self.reply(200, {"ok": True})
                if len(parts) != 3 or parts[0] != "b":
                    return self.reply(404, {"error": "no such page"})
                b, act = self.board(parts[1]), parts[2]
                who = "model" if body.get("who") == "model" else "you"
                if act == "tap":
                    b.gesture(body["x"], body["y"], body["x"], body["y"], 150)
                    sim.log.add(b.name, who, f"tap {int(body['x'])}, {int(body['y'])}")
                elif act == "hold":
                    b.gesture(body["x"], body["y"], body["x"], body["y"], 900)
                    sim.log.add(b.name, who, f"hold {int(body['x'])}, {int(body['y'])}")
                elif act == "swipe":
                    b.gesture(body["x1"], body["y1"], body["x2"], body["y2"], 250)
                    sim.log.add(b.name, who, "swipe {x1},{y1} to {x2},{y2}".format(**{k: int(body[k]) for k in ("x1", "y1", "x2", "y2")}))
                elif act == "cmd":
                    line = str(body["line"])
                    if not b.command(line):
                        return self.reply(400, {"error": "not a command for this board"})
                    sim.log.add(b.name, who, line)
                elif act == "restart":
                    b.restart()
                    sim.log.add(b.name, who, "restarted the board")
                elif act in ("ask", "note"):
                    text = str(body["text"]).strip()
                    if text:
                        sim.log.add(b.name, "ask" if act == "ask" else who, text)
                else:
                    return self.reply(404, {"error": "no such action"})
                self.reply(200, {"ok": True})
            except KeyError as e:
                self.reply(400, {"error": f"missing or unknown: {e}"})
            except (ValueError, TypeError, RuntimeError, OSError) as e:
                self.reply(409, {"error": str(e)})

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--host", default="127.0.0.1", help="0.0.0.0 lets the LAN in; there is no login")
    ap.add_argument("--port", type=int, default=8090)
    ap.add_argument("--sketch", action="store_true", help="only build/sketch (make sketch)")
    args = ap.parse_args()
    sim = Sim(args.sketch)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(sim))
    print(f"simulator on http://{args.host}:{args.port}/", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        sim.close()


if __name__ == "__main__":
    main()
