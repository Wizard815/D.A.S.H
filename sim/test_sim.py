"""Runs both simulated boards and checks that touches and frames work."""
import json
import os
import threading
import time
import unittest
import urllib.request
from http.server import ThreadingHTTPServer

import model
import server


class SimTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sim = server.Sim()
        cls.http = ThreadingHTTPServer(("127.0.0.1", 0), server.make_handler(cls.sim))
        threading.Thread(target=cls.http.serve_forever, daemon=True).start()
        cls.url = f"http://127.0.0.1:{cls.http.server_address[1]}"
        time.sleep(3)

    @classmethod
    def tearDownClass(cls):
        cls.http.shutdown()
        cls.http.server_close()
        cls.sim.close()

    def board(self, name):
        return model.Board(self.url, name, "")

    def logged(self, text, wait=5):
        end = time.time() + wait
        while time.time() < end:
            if any(text in e["text"] for e in self.sim.log.after(0)):
                return True
            time.sleep(0.1)
        return False

    def test_both_boards_draw(self):
        for name in ("dash", "watch"):
            png = self.board(name).screen()
            self.assertTrue(png.startswith(b"\x89PNG"), name)

    def test_tap_changes_the_dash_screen(self):
        dash = self.board("dash")
        before = dash.screen()
        dash.act("tap", x=288, y=450)  # the Links tab
        time.sleep(1)
        self.assertNotEqual(before, dash.screen())

    def test_truck_frame_reaches_the_dash(self):
        dash = self.board("dash")
        dash.act("cmd", line='espnow {"m":"atlas","t":"alert","s":9,"id":"a_9","lvl":3,"msg":"Test"}')
        self.assertTrue(self.logged("to phone:") or self.logged('"m":"atlas"'))

    def test_watch_call_answer_goes_to_the_phone(self):
        watch = self.board("watch")
        watch.act("cmd", line='phone {"m":"phone","t":"call","state":"ring","who":"Alex"}')
        time.sleep(1)
        ringing = watch.screen()
        watch.act("tap", x=300, y=338)  # Answer
        self.assertTrue(self.logged('to phone: {"m":"watch","t":"call","do":"answer"}'))
        time.sleep(1)
        self.assertNotEqual(ringing, watch.screen())  # the fake phone says "active"

    def test_refuses_what_it_should(self):
        def status(path, body, kind="application/json"):
            req = urllib.request.Request(self.url + path, body.encode(), {"Content-Type": kind})
            try:
                with urllib.request.urlopen(req, timeout=10) as r:
                    return r.status
            except urllib.error.HTTPError as e:
                return e.code

        self.assertEqual(415, status("/b/dash/tap", '{"x":1,"y":1}', "text/plain"))
        self.assertEqual(409, status("/b/dash/tap", '{"x":9999,"y":1}'))
        self.assertEqual(400, status("/b/dash/cmd", '{"line":"frame"}'))
        self.assertEqual(409, status("/b/dash/cmd", '{"line":"espnow {}\\nboot 1"}'))
        self.assertEqual(400, status("/b/nothing/tap", "{}"))  # no such board

    def test_model_loop_only_touches(self):
        watch = self.board("watch")
        replies = iter(['```json\n{"say":"tapping","action":{"type":"tap","x":500,"y":500}}\n```',
                        '{"say":"finished","action":{"type":"done"}}'])
        said = model.run(watch, watch.info(), "look", ("", "", ""), 3, ask=lambda *a: next(replies))
        self.assertEqual("finished", said)
        self.assertEqual({"say": "no json", "action": {"type": "done"}}, model.parse("no json"))


if __name__ == "__main__":
    unittest.main()
