#!/usr/bin/env python3
"""bmf CLI — project scaffolding and the development server.

Commands:
    bmf new NAME [--path DIR]     create a new app project
    bmf dev [--app DIR]           start the dev server (hot reload)
    bmf devices                   list connected adb devices

The dev server speaks a tiny text protocol so the in-app client can keep a
persistent connection over plain HTTP (works on WiFi, device hotspot, and USB
via `adb reverse`):

    GET /api/manifest?since=<v>&wait=<secs>
        Long-poll: holds the request open until the file version changes (or
        `wait` elapses), then replies
        "VERSION <n>\nFILE <relpath> <sha256> <size>\n...".
        With no query params it replies immediately (used by curl/tests).
    GET /api/file/<relpath> -> raw bytes
    GET /api/status -> JSON summary
"""

from __future__ import annotations

import argparse
import hashlib
import http.server
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path
from urllib.parse import unquote, urlparse

ROOT = Path(__file__).resolve().parent.parent
TEMPLATE = ROOT / "cli" / "bmf_template"


# ---------------------------------------------------------------------------
# helpers
# ---------------------------------------------------------------------------


def lan_ip() -> str:
    """Best-effort LAN address of this machine (works when the phone hotspots us)."""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("8.8.8.8", 80))
            return s.getsockname()[0]
    except OSError:
        return socket.gethostbyname(socket.gethostname())


def adb_devices() -> list[str]:
    try:
        out = subprocess.run(
            ["adb", "devices"], capture_output=True, text=True, timeout=5
        ).stdout
    except (FileNotFoundError, subprocess.TimeoutExpired):
        return []
    return [
        line.split()[0]
        for line in out.splitlines()[1:]
        if line.strip().endswith("device")
    ]


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def print_qr(url: str) -> None:
    try:
        import qrcode  # type: ignore
    except ImportError:
        print(f"\nScan this URL in the app's dev-connect screen:\n\n  {url}\n")
        print("Tip: pip install qrcode to print a scannable QR here.\n")
        return
    qr = qrcode.QRCode(border=2)
    qr.add_data(url)
    qr.make(fit=True)
    qr.print_ascii(invert=True)
    print(f"\n  {url}\n")


# ---------------------------------------------------------------------------
# project creation
# ---------------------------------------------------------------------------


def cmd_new(args: argparse.Namespace) -> int:
    target = Path(args.path) if args.path else Path.cwd() / args.name
    if target.exists() and any(target.iterdir()):
        print(f"error: {target} is not empty", file=sys.stderr)
        return 1
    if not TEMPLATE.is_dir():
        print(f"error: template missing at {TEMPLATE}", file=sys.stderr)
        return 1

    shutil.copytree(TEMPLATE, target)
    config = target / "bmf.toml"
    text = config.read_text(encoding="utf-8")
    text = text.replace("__APP_NAME__", args.name)
    text = text.replace("__APP_ID__", f"com.example.{args.name.replace('-', '_')}")
    config.write_text(text, encoding="utf-8")

    print(f"Created {target}")
    print("Next: bmf dev --app " + str(target))
    return 0


# ---------------------------------------------------------------------------
# dev server
# ---------------------------------------------------------------------------


class DevState:
    def __init__(self, root: Path) -> None:
        self.root = root
        self.version = 1
        self.files: dict[str, str] = {}
        self.cond = threading.Condition()
        self.rescan()

    def rescan(self) -> bool:
        """Returns True when something changed."""
        found: dict[str, str] = {}
        for path in sorted(self.root.rglob("*")):
            if not path.is_file():
                continue
            rel = path.relative_to(self.root).as_posix()
            if rel.startswith("."):
                continue
            found[rel] = sha256(path.read_bytes())
        with self.cond:
            changed = found != self.files
            if changed:
                self.files = found
                self.version += 1
                self.cond.notify_all()
            return changed

    def manifest(self, since: int = 0, wait: float = 0.0) -> str:
        with self.cond:
            if wait > 0 and since == self.version and since != 0:
                deadline = time.monotonic() + wait
                while self.version == since:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        break
                    self.cond.wait(timeout=remaining)
            version = self.version
            files = dict(self.files)
        lines = [f"VERSION {version}"]
        for rel, digest in files.items():
            try:
                size = (self.root / rel).stat().st_size
            except OSError:
                size = 0
            lines.append(f"FILE {rel} {digest} {size}")
        return "\n".join(lines) + "\n"

    def status_json(self) -> str:
        import json

        with self.cond:
            return json.dumps(
                {
                    "version": self.version,
                    "files": len(self.files),
                    "paths": sorted(self.files),
                }
            )

    def file(self, rel: str) -> bytes | None:
        clean = (self.root / rel).resolve()
        if not str(clean).startswith(str(self.root.resolve())):
            return None
        return clean.read_bytes() if clean.is_file() else None


def make_handler(state: DevState) -> type[http.server.BaseHTTPRequestHandler]:
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *a: object) -> None:
            print("  " + (fmt % a))

        def _send(self, body: bytes, content_type: str = "text/plain") -> None:
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self) -> None:  # noqa: N802
            parsed = urlparse(self.path)
            path = parsed.path
            if path == "/health":
                self._send(b"bmf-dev ok\n")
            elif path == "/api/status":
                self._send(state.status_json().encode(), "application/json")
            elif path == "/api/manifest":
                from urllib.parse import parse_qs

                query = parse_qs(parsed.query)
                try:
                    since = int(query.get("since", ["0"])[0])
                except ValueError:
                    since = 0
                try:
                    wait = float(query.get("wait", ["0"])[0])
                except ValueError:
                    wait = 0.0
                wait = max(0.0, min(wait, 30.0))
                self._send(state.manifest(since, wait).encode())
            elif path.startswith("/api/file/"):
                rel = unquote(path[len("/api/file/") :])
                data = state.file(rel)
                if data is None:
                    self.send_error(404)
                    return
                self._send(data, "application/octet-stream")
            else:
                self.send_error(404)

    return Handler


def cmd_dev(args: argparse.Namespace) -> int:
    app = Path(args.app).resolve()
    if not app.is_dir():
        print(f"error: {app} does not exist", file=sys.stderr)
        return 1

    state = DevState(app)
    port = args.port
    host_ip = lan_ip()

    url_host = "127.0.0.1" if args.usb else host_ip
    url = f"http://{url_host}:{port}/"

    if args.usb:
        devices = adb_devices()
        if not devices:
            print("warning: no adb device found for USB reverse", file=sys.stderr)
        for device in devices:
            result = subprocess.run(
                ["adb", "-s", device, "reverse", f"tcp:{port}", f"tcp:{port}"],
                capture_output=True,
                text=True,
            )
            if result.returncode == 0:
                print(f"USB reverse ok ({device}): tcp:{port} -> device")
            else:
                print(
                    f"warning: adb reverse failed ({device}): {result.stderr.strip()}",
                    file=sys.stderr,
                )
                continue
            if args.package:
                subprocess.run(
                    [
                        "adb",
                        "-s",
                        device,
                        "shell",
                        "am",
                        "start",
                        "-n",
                        f"{args.package}/com.shrawan13.bmf.BmfActivity",
                    ],
                    capture_output=True,
                )
                time.sleep(0.5)
            # Delivered live if the app is running; the launcher's URL field
            # (seeded from the last connect) covers the cold-start case.
            subprocess.run(
                [
                    "adb",
                    "-s",
                    device,
                    "shell",
                    "am",
                    "broadcast",
                    "-a",
                    "bmf.dev.url",
                    "--es",
                    "url",
                    url,
                ],
                capture_output=True,
            )
            print(f"  dev URL sent to {device}: {url}")
    print(f"bmf dev server serving {app}")
    print(f"  LAN/USB URL: {url}")
    print("  In the app launcher: Connect USB (or scan the QR).")
    print("  Shake the phone for debug options. Press Ctrl+C to stop.\n")
    if not args.no_qr:
        print_qr(url)

    server = http.server.ThreadingHTTPServer(("0.0.0.0", port), make_handler(state))
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()

    try:
        while True:
            time.sleep(0.5)
            if state.rescan():
                print(f"  hot reload -> version {state.version}")
    except KeyboardInterrupt:
        print("\nstopping dev server")
        server.shutdown()
        return 0


def cmd_devices(_: argparse.Namespace) -> int:
    devices = adb_devices()
    if not devices:
        print("no connected devices")
    for d in devices:
        print(d)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(prog="bmf", description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p_new = sub.add_parser("new", help="create a new project")
    p_new.add_argument("name")
    p_new.add_argument("--path", help="destination directory")
    p_new.set_defaults(func=cmd_new)

    p_dev = sub.add_parser("dev", help="start the dev server")
    p_dev.add_argument("--app", default="app", help="app source directory")
    p_dev.add_argument("--port", type=int, default=8787)
    p_dev.add_argument("--usb", action="store_true", help="use adb reverse")
    p_dev.add_argument(
        "--package",
        help="app package to launch before broadcasting the dev URL (USB mode)",
    )
    p_dev.add_argument("--no-qr", action="store_true")
    p_dev.set_defaults(func=cmd_dev)

    p_dev = sub.add_parser("devices", help="list adb devices")
    p_dev.set_defaults(func=cmd_devices)

    args = parser.parse_args()
    return int(args.func(args))


if __name__ == "__main__":
    raise SystemExit(main())
