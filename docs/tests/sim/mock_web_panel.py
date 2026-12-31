#!/usr/bin/env python3
"""Local mock HTTP server for the GO-GO embedded web panel (offline loopback only)."""
import argparse
import json
import re
import struct
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

f32 = lambda x: struct.unpack("f", struct.pack("f", float(x)))[0]


def grid_count(a, b):
    n = int(f32(f32(f32(b) - f32(a)) - f32(0.2)) / f32(0.2)) + 1
    return max(1, min(255, n))


def grid_freq(a, i):
    return round(float(f32(f32(a + 0.1) + f32(f32(0.2) * f32(i)))), 4)


REGIONS = [
    ("EU868", 863.0, 870.0),
    ("RU864", 864.0, 870.0),
    ("US915", 902.0, 928.0),
    ("AU915", 915.0, 928.0),
    ("AS923", 920.0, 925.0),
    ("IN865", 865.0, 867.0),
    ("KR920", 920.9, 923.3),
    ("CN470", 470.0, 490.0),
]
GRIDS = [[grid_freq(a, i) for i in range(grid_count(a, b))] for _, a, b in REGIONS]
KEYS = [
    {"c": 44, "n": "Space"}, {"c": 40, "n": "Enter"}, {"c": 41, "n": "Esc"},
    {"c": 79, "n": "Right"}, {"c": 80, "n": "Left"}, {"c": 82, "n": "Up"},
    {"c": 81, "n": "Down"}, {"c": 75, "n": "PgUp"}, {"c": 78, "n": "PgDn"},
    {"c": 62, "n": "F5"}, {"c": 5, "n": "B"},
]


def parse_multipart(body, content_type):
    m = re.search(r'boundary=(?:"([^"]+)"|([^;]+))', content_type or "")
    if not m:
        return {}
    boundary = (m.group(1) or m.group(2)).strip().encode("latin1")
    delim = b"--" + boundary
    fields = {}
    for part in body.split(delim):
        if not part or part in (b"\r\n", b"--\r\n", b"--"):
            continue
        if part.startswith(b"\r\n"):
            part = part[2:]
        if part.endswith(b"\r\n"):
            part = part[:-2]
        if b"\r\n\r\n" not in part:
            continue
        hdr, val = part.split(b"\r\n\r\n", 1)
        hm = re.search(rb'name="([^"]+)"', hdr)
        if hm:
            fields[hm.group(1).decode("utf-8")] = val.decode("utf-8", errors="replace")
    return fields


class State:
    def __init__(self, html_path, css_path, post_log):
        self.html = open(html_path, "rb").read()
        self.css = open(css_path, "rb").read()
        self.post_log = post_log
        self.lock = threading.Lock()
        self.posts = []
        # reset post log file
        with open(post_log, "w", encoding="utf-8") as f:
            json.dump(self.posts, f)


def make_handler(st):
    class H(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def send_json(self, obj, code=200):
            data = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            u = urlparse(self.path)
            p = u.path
            if p == "/" or p.startswith("/?"):
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(st.html)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(st.html)
                return
            if p == "/font.css":
                self.send_response(200)
                self.send_header("Content-Type", "text/css; charset=utf-8")
                self.send_header("Content-Length", str(len(st.css)))
                self.send_header("Cache-Control", "max-age=60")
                self.end_headers()
                self.wfile.write(st.css)
                return
            if p == "/api/status":
                self.send_json({
                    "name": "GO-GO-557755", "ver": st.board_version, "modeName": "OSC / WiFi",
                    "mode": 0, "out": 0, "osc": "192.168.1.50:53000", "link": False,
                    "region": "EU868", "freq": 863.1, "auto": True, "peer": "",
                    "rssi": 0, "snr": 0.0, "batt": 78, "ble": False, "wifi": True,
                    "ip": "192.168.1.80", "goKey": "Space", "panicKey": "Esc",
                    "tx": 12, "rx": 12, "id": "557755",
                })
                return
            if p == "/api/config":
                self.send_json({
                    "mode": 0, "out": 0, "region": 0, "freqAuto": True, "chan": 0,
                    "oscIp": "192.168.1.50", "oscPort": 53000, "go": "/go", "panic": "/panic",
                    "goKey": 44, "panicKey": 41, "ssid": "VenueSimNet",
                    "regions": [r[0] for r in REGIONS], "channels": GRIDS[0], "grids": GRIDS,
                    "keys": KEYS,
                })
                return
            if p == "/api/spectrum":
                levels = [int(10 + 30 * abs(((i * 37) % 64) / 63.0)) for i in range(64)]
                self.send_json({"levels": levels, "freq": 863.1, "from": 863.0, "to": 870.0})
                return
            if p == "/api/otacheck":
                self.send_json({"cur": st.board_version, "latest": st.board_version})
                return
            if p == "/api/qlab/query":
                q = parse_qs(u.query)
                addr = (q.get("addr") or [""])[0]
                if addr == "/version":
                    self.send_json({"data": "5.4.1"})
                elif addr == "/cueLists":
                    self.send_json({"data": [
                        {"number": "1", "name": "Opening chord", "type": "Audio"},
                        {"number": "2", "name": "Blackout", "type": "Lighting"},
                    ]})
                else:
                    self.send_json({"data": []})
                return
            self.send_json({"err": "not found"}, 404)

        def do_POST(self):
            u = urlparse(self.path)
            p = u.path
            ln = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(ln) if ln > 0 else b""
            if p == "/api/config":
                fields = parse_multipart(body, self.headers.get("Content-Type", ""))
                with st.lock:
                    st.posts.append({
                        "path": p,
                        "keysInOrder": list(fields.keys()),
                        "fields": fields,
                    })
                    with open(st.post_log, "w", encoding="utf-8") as f:
                        json.dump(st.posts, f, ensure_ascii=False)
                # Same response shape as web_ui.cpp handleConfigPost for unchanged WiFi/mode.
                self.send_json({"ok": True, "reboot": False})
                return
            if p == "/update":
                data = b"OK"
                self.send_response(200)
                self.send_header("Content-Type", "text/plain")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
            if p == "/api/otainstall":
                self.send_json({"ok": True})
                return
            if p in ("/api/go", "/api/panic", "/api/spectrum", "/api/qlab/cmd", "/api/factory-reset", "/api/reboot"):
                self.send_json({} if p not in ("/api/factory-reset", "/api/reboot") else {"ok": True})
                return
            self.send_json({})

    return H


def read_code_version(cfg_path):
    txt = open(cfg_path, encoding="utf-8").read()
    m = re.search(r'#define\s+GOGO_VERSION\s+"([^"]+)"', txt)
    return m.group(1) if m else "v16.20"


def main():
    default_cfg = str((__import__("pathlib").Path(__file__).resolve().parents[3]) / "config.h")
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default=default_cfg)
    ap.add_argument("--board-version", default="")
    ap.add_argument("--html", required=True)
    ap.add_argument("--css", required=True)
    ap.add_argument("--post-log", required=True)
    ap.add_argument("--port-file", required=True)
    args = ap.parse_args()

    st = State(args.html, args.css, args.post_log)
    st.board_version = args.board_version or read_code_version(args.config)
    httpd = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(st))
    httpd.daemon_threads = True
    with open(args.port_file, "w", encoding="utf-8") as f:
        f.write(str(httpd.server_address[1]))
    httpd.serve_forever()


if __name__ == "__main__":
    main()
