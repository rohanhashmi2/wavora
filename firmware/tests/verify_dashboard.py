#!/usr/bin/env python3
"""Serve embedded dashboard assets with synthetic data; test in Chromium."""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from threading import Thread
from urllib.parse import urlsplit


ROOT = Path(__file__).resolve().parent
FIRMWARE = ROOT.parent / "wavora"
CSP = ("default-src 'none'; script-src 'self'; style-src 'unsafe-inline'; connect-src 'self'; "
       "form-action 'self'; base-uri 'none'; frame-ancestors 'none'")


def asset(name, delimiter):
    source = (FIRMWARE / name).read_bytes()
    start = b'R"' + delimiter + b"("
    return source.split(start, 1)[1].split(b")" + delimiter + b'"', 1)[0]


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        route = urlsplit(self.path).path
        if route in ("/", "/test"):
            page = asset("DashboardPage.h", b"HTML")
            page = page.replace(b'<script src="/auth.js" defer></script>',
                                b'<script src="/fixture.js" defer></script>')
            page = page.replace(b'<div class="app">', b'<div class="app" data-fixture="synthetic">')
            content_type = "text/html"
        elif route == "/dashboard.js":
            page, content_type = asset("DashboardScript.h", b"JS"), "text/javascript"
        elif route == "/fixture.js":
            page, content_type = (ROOT / "dashboard_cases.js").read_bytes(), "text/javascript"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", content_type + "; charset=utf-8")
        self.send_header("Content-Security-Policy", CSP)
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(page)

    def log_message(self, *_):
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--browser", default=shutil.which("chromium") or shutil.which("google-chrome")
                        or "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
    parser.add_argument("--serve", action="store_true", help="keep a labeled synthetic preview on localhost")
    parser.add_argument("--port", type=int, default=0)
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", args.port), Fixture) as server:
        url = f"http://127.0.0.1:{server.server_port}"
        if args.serve:
            print(f"Synthetic dashboard preview: {url}", flush=True)
            server.serve_forever()
            return
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            with tempfile.TemporaryDirectory(prefix="wavora-dashboard-chrome-") as profile:
                for width in (1200, 390, 320):
                    run = subprocess.run([
                        args.browser, "--headless", "--no-first-run", "--no-default-browser-check",
                        "--disable-background-networking", "--disable-sync", f"--user-data-dir={profile}",
                        f"--window-size={max(500, width)},1000", f"--force-device-scale-factor=1",
                        "--blink-settings=hideScrollbars=true", "--dump-dom", "--virtual-time-budget=12000",
                        f"{url}/test?width={width}",
                    ], capture_output=True, text=True, timeout=30)
                    if run.returncode:
                        raise SystemExit(f"Chromium exited {run.returncode}: {run.stderr}")
                    result = re.search(r'data-test-result="([^"]+)"', run.stdout)
                    assert result and result[1] == "pass", (width, result[1] if result else run.stdout[:500])
                    print(f"Dashboard browser checks passed at {width}px")
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    main()
