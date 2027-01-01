#!/usr/bin/env python3
"""Starts the simulator in a Workshop workspace and prints its address.

  WORKSHOP_URL=http://<server>:8175 WORKSHOP_KEY=... python3 workshop.py
  ... python3 workshop.py --sketch path/name.ino

It sends this repo's firmware, watch screens and sim folder to Workshop,
builds them there and starts the page. The key needs ports=on and a workspace
(workspaces=1) in its limits. Python's standard library only.
"""
import argparse
import base64
import io
import json
import os
import sys
import tarfile
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SEND = ["sim", "firmware/src", "firmware/include/board.h", "firmware/include/secrets.example.h",
        "firmware/lib", "firmware/platformio.ini",
        "WATCH/firmware/app/components/watch_face", "WATCH/firmware/app/components/watch_link"]
SKIP = {"deps", "build", "__pycache__"}


def keep(entry):
    parts = entry.name.split("/")
    # Never send a real secrets.h; the simulator's own stand-in is not one.
    if parts[-1] == "secrets.h" and entry.name != "sim/dash/shim/secrets.h":
        return None
    return None if SKIP & set(parts) else entry


def bundle(sketch):
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w:gz") as tar:
        for path in SEND:
            tar.add(os.path.join(ROOT, path), path, filter=keep)
        if sketch:
            tar.add(sketch, "sim/sketch.ino")
    return base64.b64encode(out.getvalue()).decode()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sketch", help="run one Arduino sketch instead of D.A.S.H and the watch")
    ap.add_argument("--image", default="python:3.12")
    ap.add_argument("--offline", action="store_true", help="network off; --image is built from sim/Dockerfile")
    ap.add_argument("--hours", type=int, default=4)
    args = ap.parse_args()
    url, key = os.environ.get("WORKSHOP_URL", "").rstrip("/"), os.environ.get("WORKSHOP_KEY", "")
    if not url or not key:
        sys.exit("set WORKSHOP_URL and WORKSHOP_KEY")

    def call(path, body):
        req = urllib.request.Request(url + path, json.dumps(body).encode(),
                                     {"Authorization": "Bearer " + key, "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=960) as r:
                return json.load(r)
        except urllib.error.HTTPError as e:
            sys.exit(f"Workshop said {e.code}: {e.read().decode(errors='replace')[:400]}")

    build = "sketch SKETCH=sketch.ino SERVE=" if args.sketch else "all"
    deps = " DEPS=/opt/sim-deps" if args.offline else ""
    fetch = "" if args.offline else "make deps\n"
    spec = {
        "title": "D.A.S.H simulator" + (" (sketch)" if args.sketch else ""),
        "image": args.image, "cpus": 2, "memory_mb": 2048, "gpu": "none", "minutes": 15,
        "keep": True, "hours": args.hours, "session": "dash-sim-sketch" if args.sketch else "dash-sim",
        "ports": [8090], "network": not args.offline, "wait": 900,
        "files_b64": {"sim.tgz": bundle(args.sketch)},
        "setup": f"tar -xzf sim.tgz\ncd sim\n{fetch}make {build}{deps}\n",
    }
    if not args.offline:
        spec["packages"] = ["libcjson-dev"]
    run = call("/api/runs", spec)
    run = run.get("run", run)
    if run.get("state") != "ready":
        sys.exit(f"the workspace is {run.get('state')!r}, not ready: see {url}/runs/{run.get('id')}")
    flag = " --sketch" if args.sketch else ""
    # Start the server unless one already answers (a workspace with this session name is reused).
    up = "python3 -c 'import urllib.request as u; u.urlopen(\"http://127.0.0.1:8090/boards\")' 2>/dev/null"
    started = call(f"/api/runs/{run['id']}/exec", {
        "command": f"cd /work/sim && ({up} || (nohup python3 server.py{flag} >/work/sim.log 2>&1 &)); sleep 2; cat /work/sim.log; {up}",
        "timeout_seconds": 30})
    if started.get("exit_code") != 0:
        sys.exit("the simulator did not start: " + started.get("output", ""))
    print(started.get("output", ""))
    print(f"open {url}/api/runs/{run['id']}/port/8090/  (log in on {url} first)")


if __name__ == "__main__":
    main()
