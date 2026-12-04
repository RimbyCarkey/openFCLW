#!/usr/bin/env python3
"""Serve the module console and its bench actions on a loopback port."""

import argparse
from datetime import datetime, timezone
import errno
import fcntl
import hashlib
from html import escape
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile
from threading import Lock, Thread
from urllib.parse import unquote, urlsplit
from urllib.request import urlopen

from module_console_bench import BENCH, PROFILES, REPO, ROOT, read_json, write_json

ACTIONS = {"case": "Read case", "identify": "Identify installed firmware", "build": "Build",
           "ram-load": "Load RAM", "ram-return": "Return to installed firmware",
           "flash-daily": "Flash Daily"}
PRIVATE = BENCH / "activity"
DEFAULT_PORT = 37645
LAUNCH_MARKER = hashlib.sha256(os.fsencode(ROOT)).hexdigest()
PAGES = {"/docs/module-map.html", "/docs/module-catalog.js", "/docs/module-console-ui.js",
         "/RUNBOOK.md", "/HANDOFF.md"}


def now():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


class Bench:
    def __init__(self):
        self.token = secrets.token_urlsafe(32)
        self.guard = Lock()
        self.active = None

    def status(self):
        history = []
        if PRIVATE.is_dir():
            records = sorted(PRIVATE.glob("*/job.json"), reverse=True)[:20]
            history = [read_json(file) for file in reversed(records)]
        with self.guard:
            active = self.active is not None
        if not active:
            with (BENCH / "bench.lock").open("a") as lock:
                try:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                except BlockingIOError:
                    active = True
        if not active:
            for row in history:
                if row["state"] == "running":
                    row.update(state="interrupted", message="Operation was interrupted. Inspect the case before retrying.")
        return {"activity": history, "busy": active, "ram_held": (BENCH / "active-ram.json").exists(),
                "ram_built": (BENCH / "ram-pointer.json").exists()}

    def submit(self, body):
        action = body.get("action")
        profile = body.get("profile", "daily")
        if not isinstance(action, str) or not isinstance(profile, str) or action not in ACTIONS or profile not in PROFILES:
            raise ValueError("Unknown bench action or build profile.")
        if action == "flash-daily" and (profile != "daily" or body.get("confirm") != "FLASH DAILY"):
            raise ValueError("Select Daily and enter FLASH DAILY before starting a persistent write.")
        if action in ("ram-load", "ram-return") and profile != "ram":
            raise ValueError("Select Connected full-panel RAM for RAM operations.")

        with self.guard:
            if self.active is not None:
                raise ValueError("A bench action is already running.")
            PRIVATE.mkdir(mode=0o700, parents=True, exist_ok=True)
            lock = (BENCH / "bench.lock").open("a")
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                lock.close()
                raise ValueError("Another module console is using the bench.") from None
            runtime = Path(os.environ.get("OPENFCLW_BENCH_PYTHON",
                                         REPO / "build/dock-compare/bench-venv/bin/python"))
            if not runtime.is_file():
                lock.close()
                raise ValueError("The local bench Python environment is missing.")
            job = Path(tempfile.mkdtemp(prefix=datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%f-"),
                                        dir=PRIVATE))
            record = {"name": ACTIONS[action] + (" · " + PROFILES[profile] if action == "build" else ""),
                      "started": now(), "state": "running"}
            write_json(job / "job.json", record)
            self.active = job
            Thread(target=self.run, args=(runtime, job, record, action, profile, lock)).start()
            return record

    def run(self, runtime, job, record, action, profile, lock):
        try:
            with (job / "worker.log").open("w") as log:
                command = [runtime, ROOT / "docs/module_console_bench.py", action, job, "--profile", profile]
                child = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, cwd=ROOT,
                                       pass_fds=(lock.fileno(),))
            if child.returncode:
                last = (job / "worker.log").read_text(errors="replace").splitlines()
                message = last[-1] if last else "The worker exited before writing a result."
                record.update(state="failed", message=message[:300], log=str(job / "worker.log"))
                progress = job / "flash-progress.json"
                if progress.exists():
                    record["result"] = read_json(progress)
            else:
                record.update(state="done", result=read_json(job / "result.json"))
        except (OSError, ValueError, KeyError):
            record.update(state="failed", message="Could not read the bench operation result.", log=str(job / "worker.log"))
        finally:
            record["finished"] = now()
            try:
                write_json(job / "job.json", record)
            finally:
                with self.guard:
                    lock.close()
                    self.active = None


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def origin(self):
        return f"http://127.0.0.1:{self.server.server_port}"

    def send_data(self, status, data, content_type):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "frame-ancestors 'none'; base-uri 'none'")
        self.end_headers()
        self.wfile.write(data)

    def reply(self, status, value):
        self.send_data(status, json.dumps(value).encode(), "application/json")

    def allowed_host(self):
        return self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}"

    def authorised(self):
        token = self.headers.get("X-OpenFCLW-Session", "")
        return self.allowed_host() and secrets.compare_digest(token, self.server.bench.token)

    def do_GET(self):
        if not self.allowed_host():
            self.reply(403, {"error": "Use the local console address."})
            return
        url = urlsplit(self.path)
        page = unquote(url.path)
        if page == "/api/launcher":
            self.reply(200, {"console": LAUNCH_MARKER})
            return
        if page == "/api/status":
            if not self.authorised():
                self.reply(403, {"error": "Invalid console session."})
                return
            self.reply(200, self.server.bench.status())
            return
        if page not in PAGES and not (page.startswith("/evidence/") and Path(page).suffix == ".json"
                                      and page.count("/") == 2):
            self.reply(404, {"error": "Page not found."})
            return
        file = ROOT / page.lstrip("/")
        if not file.is_file() or not file.resolve().is_relative_to(ROOT):
            self.reply(404, {"error": "File not found."})
            return
        data = file.read_bytes()
        if page == "/docs/module-map.html":
            token = escape(self.server.bench.token)
            meta = f'<meta name="openfclw-session" content="{token}">'
            data = data.replace(b"</head>", meta.encode() + b"\n</head>", 1)
        self.send_data(200, data, mimetypes.guess_type(file)[0] or "text/plain")

    def do_POST(self):
        if not self.authorised() or self.headers.get("Origin") != self.origin():
            self.reply(403, {"error": "Invalid console origin or session."})
            return
        if self.path != "/api/jobs":
            self.reply(404, {"error": "Action route not found."})
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 2048 or self.headers.get_content_type() != "application/json":
                raise ValueError("Invalid bench request.")
            body = json.loads(self.rfile.read(length))
            if not isinstance(body, dict):
                raise ValueError("Expected a bench action object.")
            self.reply(202, self.server.bench.submit(body))
        except (ValueError, OSError) as err:
            self.reply(400, {"error": str(err)})


def open_console(url, enabled):
    print(url, flush=True)
    opener = shutil.which("xdg-open")
    if enabled and opener:
        subprocess.Popen([opener, url], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-browser", action="store_true")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    args = parser.parse_args()
    os.umask(0o077)
    BENCH.mkdir(mode=0o700, parents=True, exist_ok=True)
    try:
        server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    except OSError as error:
        if error.errno != errno.EADDRINUSE:
            raise
        base = f"http://127.0.0.1:{args.port}"
        try:
            with urlopen(base + "/api/launcher", timeout=2) as reply:
                existing = json.load(reply)
        except (OSError, ValueError):
            existing = {}
        if existing != {"console": LAUNCH_MARKER}:
            raise SystemExit(f"Port {args.port} belongs to another service.") from None
        open_console(base + "/docs/module-map.html#bench-heading", not args.no_browser)
        return
    with server:
        server.bench = Bench()
        url = f"http://127.0.0.1:{server.server_port}/docs/module-map.html#bench-heading"
        open_console(url, not args.no_browser)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            sys.exit(0)


if __name__ == "__main__":
    main()
