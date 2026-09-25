"""Live tuning of the demura strength curve.

Usage: python tune_server.py        (no admin needed; config.txt is user-writable after install)
Opens http://127.0.0.1:8766/ as a maximized app window (not fullscreen, which bypasses DWM).

The page shows flat grey levels; every change is written to the installed config.txt, which the
DLL inside DWM re-reads within ~0.5 s, so what you see is the real correction.
"""
import json
import os
import re
import subprocess
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
INSTALLED = Path(os.environ.get("SYSTEMROOT", r"C:\Windows")) / "Temp" / "demura" / "config.txt"
CONFIG = INSTALLED if INSTALLED.exists() else HERE / "demura" / "config.txt"
PORT = 8766
MAX_KNOTS = 8


def read_config():
    cfg = {"enabled": True, "sdr_white_nits": 200.0, "curve": []}
    for line in CONFIG.read_text(encoding="utf-8").splitlines():
        if line.startswith("#") or "=" not in line:
            continue
        key, val = line.split("=", 1)
        if key == "enabled":
            cfg["enabled"] = val.strip() != "0"
        elif key == "sdr_white_nits":
            cfg["sdr_white_nits"] = float(val)
        elif key == "curve":
            cfg["curve"] = [[float(n), float(s)] for n, s in (p.split(":") for p in val.split(",") if ":" in p)]
    return cfg


def write_config(update):
    """Replace only the keys we tune; keep comments and every other line as they are."""
    lines = {}
    if "enabled" in update:
        lines["enabled"] = "1" if update["enabled"] else "0"
    if "sdr_white_nits" in update:
        w = float(update["sdr_white_nits"])
        if not 1 <= w <= 10000:
            raise ValueError("sdr_white_nits out of range")
        lines["sdr_white_nits"] = f"{w:g}"
    if "curve" in update:
        knots = sorted((float(n), float(s)) for n, s in update["curve"])
        if len(knots) > MAX_KNOTS or any(n <= 0 or not -3 <= s <= 3 for n, s in knots):
            raise ValueError("bad curve")
        if len({n for n, _ in knots}) != len(knots):
            raise ValueError("duplicate knot")
        lines["curve"] = ",".join(f"{n:.4g}:{s:.3f}" for n, s in knots)

    text = CONFIG.read_text(encoding="utf-8").splitlines()
    for key, val in lines.items():
        pat = re.compile(rf"^{key}=")
        for i, line in enumerate(text):
            if pat.match(line):
                text[i] = f"{key}={val}"
                break
        else:
            text.append(f"{key}={val}")
    CONFIG.write_text("\n".join(text) + "\n", encoding="utf-8")


class Handler(BaseHTTPRequestHandler):
    def _send(self, code, body, ctype="application/json"):
        data = body if isinstance(body, bytes) else body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path in ("/", "/tune.html"):
            self._send(200, (HERE / "tune.html").read_bytes(), "text/html; charset=utf-8")
        elif self.path == "/api/config":
            self._send(200, json.dumps({**read_config(), "path": str(CONFIG)}))
        else:
            self._send(404, "{}")

    def do_POST(self):
        if self.path != "/api/config":
            return self._send(404, "{}")
        try:
            body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))))
            write_config(body)
            self._send(200, json.dumps(read_config()))
        except (ValueError, KeyError, TypeError) as e:
            self._send(400, json.dumps({"error": str(e)}))

    def log_message(self, *args):
        pass


def open_app_window(url):
    """Chromium "app" window: no tabs or address bar, maximized. Not real fullscreen on purpose:
    a fullscreen window is scanned out by independent flip and never passes through DWM,
    so the correction would not be visible."""
    candidates = [
        Path(os.environ.get("PROGRAMFILES", "")) / "Google/Chrome/Application/chrome.exe",
        Path(os.environ.get("PROGRAMFILES(X86)", "")) / "Google/Chrome/Application/chrome.exe",
        Path(os.environ.get("LOCALAPPDATA", "")) / "Google/Chrome/Application/chrome.exe",
        Path(os.environ.get("PROGRAMFILES(X86)", "")) / "Microsoft/Edge/Application/msedge.exe",
        Path(os.environ.get("PROGRAMFILES", "")) / "Microsoft/Edge/Application/msedge.exe",
    ]
    for exe in candidates:
        if exe.is_file():
            subprocess.Popen([str(exe), f"--app={url}", "--start-maximized"])
            return
    webbrowser.open(url)


if __name__ == "__main__":
    print(f"editing {CONFIG}")
    if CONFIG != INSTALLED:
        print("(not installed yet — changes go to the project copy and affect nothing until install)")
    server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    url = f"http://127.0.0.1:{PORT}/"
    print(f"open {url}  (Ctrl+C to stop)")
    open_app_window(url)
    server.serve_forever()
