#!/usr/bin/env python3
"""A vision model looks at a simulated board and taps it.

  python3 model.py --board dash "Open the Atlas screen and say what it shows"
  python3 model.py --watch          # answer what is typed on the page

The model is any OpenAI-compatible server that takes pictures: Argos, or
another. Set MODEL_URL (ending in /v1), MODEL and, if it wants one,
MODEL_KEY. Python's standard library only.
"""
import argparse
import base64
import json
import os
import re
import sys
import time
import urllib.request

PROMPT = """You are testing the screen of a small device: {title}.
You get a picture of the screen and a task or question. Reply with ONE JSON object and nothing else:
{{"say": "one or two plain sentences about what you see or did",
 "action": {{"type": "tap" | "hold" | "swipe" | "done", "x": 0, "y": 0, "x2": 0, "y2": 0}}}}
Coordinates run from 0 to 1000 across the picture's width and down its height.
Tap the middle of a button, tab or card to use it. "swipe" goes from x,y to x2,y2.
Use "done" when the task is finished or the question is answered. Report only what the picture shows.
If something looks wrong (cut-off text, overlap, hard to read, too small to tap), say so."""


class Board:
    def __init__(self, base, name, key):
        self.base, self.name, self.key = base.rstrip("/"), name, key

    def request(self, path, body=None):
        headers = {"Content-Type": "application/json"}
        if self.key:  # the bench's key, or a Workshop key behind its port proxy
            headers["Authorization"] = "Bearer " + self.key
        data = None if body is None else json.dumps(body).encode()
        with urllib.request.urlopen(urllib.request.Request(f"{self.base}/{path}", data, headers), timeout=30) as r:
            return r.read()

    def info(self):
        return next(b for b in json.loads(self.request("boards")) if b["name"] == self.name)

    def screen(self):
        return self.request(f"b/{self.name}/screen.png")

    def act(self, what, **body):
        self.request(f"b/{self.name}/{what}", {"who": "model", **body})

    def events(self, after):
        return json.loads(self.request(f"events?after={after}"))


def parse(reply):
    """The first JSON object in the reply; models add fences and chatter."""
    start = reply.find("{")
    if start >= 0:
        try:
            obj, _ = json.JSONDecoder().raw_decode(reply[start:])
            if isinstance(obj, dict):
                return obj
        except ValueError:
            pass
    return {"say": re.sub(r"\s+", " ", reply).strip(), "action": {"type": "done"}}


def pixel(v, size):
    return max(0, min(size - 1, round(float(v) * size / 1000)))


def apply(board, info, action):
    """Does the model's action. It can only touch the screen. False: finished."""
    kind = action.get("type")
    w, h = info["width"], info["height"]
    if kind in ("tap", "hold"):
        board.act(kind, x=pixel(action["x"], w), y=pixel(action["y"], h))
    elif kind == "swipe":
        board.act("swipe", x1=pixel(action["x"], w), y1=pixel(action["y"], h),
                  x2=pixel(action["x2"], w), y2=pixel(action["y2"], h))
    else:
        return False
    return True


def chat(url, model, key, messages):
    headers = {"Content-Type": "application/json", "X-Argos-Priority": "low"}
    if key:
        headers["Authorization"] = "Bearer " + key
    body = {"model": model, "messages": messages, "temperature": 0, "max_tokens": 600}
    req = urllib.request.Request(url.rstrip("/") + "/chat/completions", json.dumps(body).encode(), headers)
    with urllib.request.urlopen(req, timeout=300) as r:
        return json.load(r)["choices"][0]["message"]["content"] or ""


def run(board, info, task, model, steps, ask=chat):
    """Looks, acts and looks again until the model says done."""
    done_before = []
    for step in range(steps):
        picture = base64.b64encode(board.screen()).decode()
        text = f"Task: {task}\nSteps so far: {'; '.join(done_before) or 'none'}"
        reply = parse(ask(*model, [
            {"role": "system", "content": PROMPT.format(title=info["title"])},
            {"role": "user", "content": [
                {"type": "text", "text": text},
                {"type": "image_url", "image_url": {"url": "data:image/png;base64," + picture}}]},
        ]))
        said = str(reply.get("say", ""))
        action = reply.get("action") if isinstance(reply.get("action"), dict) else {"type": "done"}
        print(f"step {step + 1}: {said} {json.dumps(action)}", flush=True)
        if said:
            board.act("note", text=said)
        try:
            if not apply(board, info, action):
                return said
        except (KeyError, ValueError, TypeError, OSError) as e:
            done_before.append(f"that action failed ({e})")
            continue
        done_before.append(f"{action.get('type')} at {action.get('x')},{action.get('y')}: {said}")
        time.sleep(1)
    board.act("note", text=f"Stopped after {steps} steps.")
    return ""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("task", nargs="?")
    ap.add_argument("--url", default="http://127.0.0.1:8090", help="the simulator")
    ap.add_argument("--board", default="dash", help="dash, watch, sketch, phone or codebox-phone (the tab's board)")
    ap.add_argument("--steps", type=int, default=6)
    ap.add_argument("--watch", action="store_true", help="answer the page's Ask box, on the board it was typed on")
    args = ap.parse_args()
    model = (os.environ.get("MODEL_URL", ""), os.environ.get("MODEL", ""), os.environ.get("MODEL_KEY", ""))
    if not model[0] or not model[1]:
        sys.exit("set MODEL_URL (http://<argos>/v1) and MODEL")
    key = os.environ.get("BOARD_KEY", "")
    if not args.watch:
        if not args.task:
            sys.exit("give a task, or use --watch")
        board = Board(args.url, args.board, key)
        run(board, board.info(), args.task, model, args.steps)
        return
    seen = max((e["n"] for e in Board(args.url, args.board, key).events(0)), default=0)
    print("waiting for questions on the page")
    while True:
        try:
            for e in Board(args.url, args.board, key).events(seen):
                seen = e["n"]
                if e["who"] == "ask":
                    board = Board(args.url, e["board"], key)
                    try:
                        run(board, board.info(), e["text"], model, args.steps)
                    except (OSError, KeyError, ValueError) as err:
                        board.act("note", text=f"The model did not answer: {err}")
        except OSError as err:
            print(f"simulator not answering: {err}", file=sys.stderr)
        time.sleep(1)


if __name__ == "__main__":
    main()
