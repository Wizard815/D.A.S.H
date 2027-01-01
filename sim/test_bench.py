"""The bench against a fake serial port (a pty) and a fake adb.

Needs no emulator build and no devices.
"""
import json
import os
import pty
import stat
import subprocess
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer

import bench
import model
import server

FAKE_ADB = r"""#!/usr/bin/env python3
import os, struct, sys, zlib
here = os.path.dirname(os.path.abspath(__file__))
args = sys.argv[1:]
with open(os.path.join(here, "calls"), "a") as f:
    f.write(" ".join(args) + "\n")
if args == ["devices"]:
    print("List of devices attached")
    try:
        print(open(os.path.join(here, "devices")).read())
    except OSError:
        pass
elif "screencap" in args:
    def chunk(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    w, h = 108, 240
    sys.stdout.buffer.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                            + chunk(b"IDAT", zlib.compress(b"\x00" * ((w * 3 + 1) * h))) + chunk(b"IEND", b""))
elif "logcat" in args:
    print("E/demo: something broke")
"""
KEY = "test-key-of-some-length"


class BenchTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        adb = os.path.join(self.dir.name, "adb")
        with open(adb, "w") as f:
            f.write(FAKE_ADB)
        os.chmod(adb, stat.S_IRWXU)
        old, bench.ADB = bench.ADB, adb
        self.addCleanup(setattr, bench, "ADB", old)
        self.log = server.Log()
        self.bench = bench.Bench(self.log, {}, patterns=(os.path.join(self.dir.name, "tty*"),))
        self.addCleanup(self.bench.close)
        self.http = ThreadingHTTPServer(("127.0.0.1", 0), server.make_handler(self.bench, KEY))
        threading.Thread(target=self.http.serve_forever, daemon=True).start()
        self.addCleanup(self.http.server_close)
        self.addCleanup(self.http.shutdown)
        self.url = f"http://127.0.0.1:{self.http.server_address[1]}"

    def plug_phone(self, state="device", serial="R5TEST"):
        with open(os.path.join(self.dir.name, "devices"), "w") as f:
            f.write(f"{serial}\t{state}\n")

    def plug_board(self):
        """A pty as the serial port. Returns the board's end of it."""
        board, port = pty.openpty()
        link = os.path.join(self.dir.name, "ttyFAKE")
        os.symlink(os.ttyname(port), link)
        os.close(port)
        self.addCleanup(lambda: self.close_fd(board))
        return board, link

    def close_fd(self, fd):
        try:
            os.close(fd)
        except OSError:
            pass

    def call(self, path, body=None, key=KEY):
        req = urllib.request.Request(self.url + path, None if body is None else json.dumps(body).encode(),
                                     {"Content-Type": "application/json", "Authorization": "Bearer " + key})
        try:
            with urllib.request.urlopen(req, timeout=20) as r:
                return r.status, r.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def calls(self):
        with open(os.path.join(self.dir.name, "calls")) as f:
            return f.read().splitlines()

    def logged(self, text, wait=5):
        end = time.time() + wait
        while time.time() < end:
            if any(text in e["text"] for e in self.log.after(0)):
                return True
            time.sleep(0.05)
        return False

    def names(self):
        return [b["name"] for b in json.loads(self.call("/boards")[1])]

    def test_needs_the_key(self):
        self.assertEqual(401, self.call("/boards", key="wrong")[0])
        self.assertEqual(401, self.call("/connect", {"port": "x"}, key="")[0])

    def test_phone_comes_and_goes(self):
        self.bench.refresh()
        self.assertEqual([], self.names())
        self.plug_phone("unauthorized")
        self.bench.refresh()
        self.assertEqual([], self.names())
        self.assertTrue(self.logged("accept the USB debugging"))
        self.plug_phone()
        self.bench.refresh()
        self.assertEqual(["phone"], self.names())
        self.plug_phone("offline")
        self.bench.refresh()
        self.assertEqual([], self.names())

    def test_phone_screen_and_touch(self):
        self.plug_phone()
        self.bench.refresh()
        self.assertTrue(self.call("/b/phone/screen.png")[1].startswith(b"\x89PNG"))
        self.assertEqual(200, self.call("/b/phone/tap", {"x": 5, "y": 6})[0])
        self.assertEqual(200, self.call("/b/phone/swipe", {"x1": 1, "y1": 2, "x2": 3, "y2": 4})[0])
        self.assertEqual(200, self.call("/b/phone/cmd", {"line": "back"})[0])
        self.assertEqual(200, self.call("/b/phone/cmd", {"line": "errors"})[0])
        self.assertTrue(self.logged("something broke"))
        calls = self.calls()
        for want in ("-s R5TEST shell input tap 5 6", "-s R5TEST shell input swipe 1 2 3 4 250",
                     "-s R5TEST shell input keyevent 4"):
            self.assertIn(want, calls)
        self.assertEqual(409, self.call("/b/phone/tap", {"x": 999, "y": 1})[0])
        self.assertEqual(400, self.call("/b/phone/cmd", {"line": "back; reboot"})[0])
        self.assertFalse(any("reboot" in c for c in self.calls()))
        # the model's loop works on a phone as on a simulated board
        phone = model.Board(self.url, "phone", KEY)
        replies = iter(['{"say":"tap","action":{"type":"tap","x":500,"y":500}}',
                        '{"say":"done","action":{"type":"done"}}'])
        self.assertEqual("done", model.run(phone, phone.info(), "look", ("", "", ""), 3,
                                           ask=lambda *a: next(replies)))
        self.assertIn("-s R5TEST shell input tap 54 120", self.calls())

    def test_serial_waits_for_connect(self):
        board, link = self.plug_board()
        self.bench.refresh()
        self.assertEqual([], self.names())  # never opened by itself
        self.assertEqual([{"port": link, "label": "ttyFAKE", "connected": False, "busy": False}],
                         json.loads(self.call("/ports")[1]))
        self.assertEqual(409, self.call("/connect", {"port": "/etc/passwd"})[0])
        self.assertEqual(200, self.call("/connect", {"port": link})[0])
        self.assertEqual(["esp"], self.names())
        os.write(board, b"hello from the board\r\n")
        self.assertTrue(self.logged("hello from the board"))
        self.assertEqual(200, self.call("/b/esp/cmd", {"line": "ping"})[0])
        self.assertEqual(b"ping\n", os.read(board, 100))
        self.assertEqual(409, self.call("/b/esp/screen.png")[0])
        self.assertEqual(409, self.call("/b/esp/restart", {})[0])  # a pty has no reset line
        os.close(board)  # unplugged
        time.sleep(0.5)
        self.bench.refresh()
        self.assertEqual([], self.names())
        self.assertTrue(self.logged("went away"))

    def test_disconnect_stays_off(self):
        board, link = self.plug_board()
        self.bench.connect(link)
        self.bench.disconnect(link)
        self.bench.refresh()
        self.assertEqual([], self.names())

    def test_named_port_connects_by_itself(self):
        board, link = self.plug_board()
        self.bench.wanted = link
        self.bench.refresh()
        self.assertEqual(["esp"], self.names())

    def test_port_held_by_another_program_is_refused(self):
        board, link = self.plug_board()
        holder = subprocess.Popen(["sleep", "30"], stdin=os.open(link, os.O_RDWR | os.O_NOCTTY))
        self.addCleanup(holder.wait)
        self.addCleanup(holder.kill)
        time.sleep(0.2)
        self.assertTrue(self.bench.ports()[0]["busy"])
        self.assertEqual(409, self.call("/connect", {"port": link})[0])

    def test_skipped_port_is_never_listed(self):
        board, link = self.plug_board()
        self.bench.skip = ["*FAKE*"]
        self.bench.wanted = link
        self.bench.refresh()
        self.assertEqual([], self.bench.ports())
        self.assertEqual([], self.names())
        self.assertEqual(409, self.call("/connect", {"port": link})[0])

    def test_station_works_a_board_on_another_computer(self):
        # self.bench is the helper on the server; the station has no USB.
        board, link = self.plug_board()
        self.plug_phone()
        self.bench.refresh()
        log = server.Log()
        station = bench.Bench(log, {}, usb=False, hosts=[bench.Host("codebox", self.url, KEY)])
        http = ThreadingHTTPServer(("127.0.0.1", 0), server.make_handler(station, KEY))
        threading.Thread(target=http.serve_forever, daemon=True).start()
        self.addCleanup(http.server_close)
        self.addCleanup(http.shutdown)
        self.url = f"http://127.0.0.1:{http.server_address[1]}"  # talk to the station

        station.refresh()
        self.assertEqual(["codebox-phone"], self.names())
        self.assertEqual("codebox|" + link, json.loads(self.call("/ports")[1])[0]["port"])
        self.assertEqual(200, self.call("/connect", {"port": "codebox|" + link})[0])
        self.assertEqual(["codebox-esp", "codebox-phone"], sorted(self.names()))
        self.assertTrue(self.call("/b/codebox-phone/screen.png")[1].startswith(b"\x89PNG"))
        self.assertEqual(200, self.call("/b/codebox-phone/tap", {"x": 7, "y": 8})[0])
        self.assertIn("-s R5TEST shell input tap 7 8", self.calls())
        self.assertEqual(200, self.call("/b/codebox-esp/cmd", {"line": "ping"})[0])
        self.assertEqual(b"ping\n", os.read(board, 100))
        os.write(board, b"pong from codebox\n")
        time.sleep(0.5)
        station.refresh()
        self.assertTrue(any(e["board"] == "codebox-esp" and e["text"] == "pong from codebox" for e in log.after(0)))
        self.assertEqual(200, self.call("/disconnect", {"port": "codebox|" + link})[0])
        self.assertEqual(["codebox-phone"], self.names())

    def test_station_says_when_a_computer_is_off(self):
        log = server.Log()
        station = bench.Bench(log, {}, usb=False, hosts=[bench.Host("unraid", "http://127.0.0.1:1", KEY)])
        station.refresh()
        station.refresh()
        self.assertEqual(["unraid isn't answering"], [e["text"] for e in log.after(0)])


if __name__ == "__main__":
    unittest.main()
