#!/usr/bin/env python3
"""Pocket Control Deck command gateway: an authenticated allow-list in front of
Companion, Home Assistant, HTTP and OSC targets.

Why: hiding a button on a deck is not a security boundary. For event deployments
where operators should only trigger selected actions, the deck talks to this
gateway instead of the real systems. The gateway holds the real credentials,
knows which device may run which command, and refuses everything else.

Deck action:   {"type": "gateway", "target": "ops", "command": "blackout"}
Deck request:  POST /v1/commands/<command>
               Authorization: Bearer <device token>
               X-PCD-Device: <hostname>  X-PCD-Timestamp: <unix s>  X-PCD-Request-Id: <unique>

Python 3.9+ standard library only. Usage:
    python pcd_gateway.py --config gateway.json
    python pcd_gateway.py --new-token            # prints a token and its sha256 for the config
"""
from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import secrets
import socket
import ssl
import struct
import sys
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VERSION = "1.0"


def sha256_hex(s: str) -> str:
    return hashlib.sha256(s.encode("utf-8")).hexdigest()


# ---------------------------------------------------------------------------- OSC
def _osc_str(s: str) -> bytes:
    b = s.encode("utf-8") + b"\0"
    return b + b"\0" * ((4 - len(b) % 4) % 4)


def osc_message(address: str, args: list) -> bytes:
    if not address.startswith("/"):
        raise ValueError("OSC address must start with /")
    tags, data = ",", b""
    for a in args:
        if isinstance(a, bool):
            tags += "T" if a else "F"
        elif isinstance(a, int):
            tags += "i"
            data += struct.pack(">i", a)
        elif isinstance(a, float):
            tags += "f"
            data += struct.pack(">f", a)
        else:
            tags += "s"
            data += _osc_str(str(a))
    return _osc_str(address) + _osc_str(tags) + data


# ---------------------------------------------------------------------------- core
class Gateway:
    def __init__(self, config: dict, audit=None):
        self.cfg = config
        self.devices = config.get("devices", {})
        self.commands = config.get("commands", {})
        self.max_skew = int(config.get("max_skew_s", 30))
        self.rate = int(config.get("rate_limit_per_min", 60))
        self.seen: dict[str, float] = {}
        self.hits: dict[str, list[float]] = {}
        self.lock = threading.Lock()
        self.audit = audit or (lambda rec: print(json.dumps(rec), flush=True))
        self.timeout = float(config.get("backend_timeout_s", 3))
        for name, c in self.commands.items():
            if c.get("type") not in ("companion", "ha", "http", "osc"):
                raise ValueError(f"command {name}: unknown type {c.get('type')}")

    def check(self, command: str, headers: dict) -> tuple[int, str, str]:
        """Returns (status, message, device)."""
        device = headers.get("x-pcd-device", "")
        auth = headers.get("authorization", "")
        if not auth.startswith("Bearer "):
            return 401, "missing bearer token", device
        dev = self.devices.get(device)
        token_hash = sha256_hex(auth[7:].strip())
        if not dev or not hmac.compare_digest(token_hash, dev.get("token_sha256", "")):
            return 401, "unknown device or bad token", device
        if command not in dev.get("allow", []):
            return 403, "command not allowed for this device", device
        if command not in self.commands:
            return 404, "unknown command", device
        now = time.time()
        if self.max_skew:
            try:
                ts = float(headers.get("x-pcd-timestamp", "0"))
            except ValueError:
                ts = 0
            if abs(now - ts) > self.max_skew:
                return 400, "stale or future request (check the deck clock / NTP)", device
        rid = headers.get("x-pcd-request-id", "")
        if not rid:
            return 400, "missing request id", device
        with self.lock:
            for k in [k for k, t in self.seen.items() if now - t > max(self.max_skew, 60) * 2]:
                del self.seen[k]
            key = f"{device}:{rid}"
            if key in self.seen:
                return 409, "duplicate request ignored", device
            self.seen[key] = now
            hits = [t for t in self.hits.get(device, []) if now - t < 60]
            if len(hits) >= self.rate:
                return 429, "rate limit exceeded", device
            hits.append(now)
            self.hits[device] = hits
        return 200, "ok", device

    def execute(self, command: str) -> tuple[bool, str]:
        c = self.commands[command]
        t = c["type"]
        if t == "osc":
            pkt = osc_message(c["address"], c.get("args", []))
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
                s.sendto(pkt, (c["host"], int(c["port"])))
            return True, "osc sent"
        headers = dict(c.get("headers", {}))
        body = None
        method = c.get("method", "POST")
        url = c["url"]
        if t == "ha":
            token = os.environ.get(c.get("token_env", "HA_TOKEN"), "")
            if not token:
                return False, "Home Assistant token missing on the gateway"
            domain, service = c["service"].split(".", 1)
            url = url.rstrip("/") + f"/api/services/{domain}/{service}"
            headers["Authorization"] = f"Bearer {token}"
            headers["Content-Type"] = "application/json"
            body = json.dumps({**c.get("data", {}), **({"entity_id": c["entity_id"]} if "entity_id" in c else {})}).encode()
            method = "POST"
        elif t == "http" and c.get("body") is not None:
            b = c["body"]
            body = (json.dumps(b) if not isinstance(b, str) else b).encode()
            headers.setdefault("Content-Type", "application/json" if not isinstance(b, str) else "text/plain")
        for k, v in list(headers.items()):
            if isinstance(v, str) and v.startswith("env:"):
                headers[k] = os.environ.get(v[4:], "")
        req = urllib.request.Request(url, data=body if body is not None else (b"" if method != "GET" else None),
                                     method=method, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as r:
                return 200 <= r.status < 300, f"backend HTTP {r.status}"
        except Exception as e:  # noqa: BLE001 - report any backend failure
            return False, f"backend error: {e}"


def make_handler(gw: Gateway):
    class Handler(BaseHTTPRequestHandler):
        server_version = f"pcd-gateway/{VERSION}"

        def log_message(self, fmt, *args):  # quiet default logging; we audit instead
            pass

        def reply(self, code: int, obj: dict):
            data = json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if self.path == "/v1/health":
                return self.reply(200, {"ok": True, "version": VERSION})
            self.reply(404, {"ok": False, "error": "not found"})

        def do_POST(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n:
                self.rfile.read(min(n, 4096))
            if not self.path.startswith("/v1/commands/"):
                return self.reply(404, {"ok": False, "error": "not found"})
            command = self.path[len("/v1/commands/"):].split("?")[0]
            hdrs = {k.lower(): v for k, v in self.headers.items()}
            code, msg, device = gw.check(command, hdrs)
            rec = {"ts": time.strftime("%Y-%m-%dT%H:%M:%S"), "device": device, "command": command,
                   "client": self.client_address[0], "status": code, "message": msg}
            if code != 200:
                gw.audit(rec)
                return self.reply(code, {"ok": False, "error": msg})
            ok, detail = gw.execute(command)
            rec.update(status=200 if ok else 502, message=detail)
            gw.audit(rec)
            self.reply(200 if ok else 502, {"ok": ok, "message": detail})

    return Handler


def serve(config: dict, host: str | None = None, port: int | None = None) -> ThreadingHTTPServer:
    gw = Gateway(config)
    listen = config.get("listen", {})
    srv = ThreadingHTTPServer((host or listen.get("host", "0.0.0.0"), port if port is not None else int(listen.get("port", 8443))),
                              make_handler(gw))
    if listen.get("tls_cert") and listen.get("tls_key"):
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        ctx.load_cert_chain(listen["tls_cert"], listen["tls_key"])
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    return srv


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--config", help="gateway JSON configuration")
    ap.add_argument("--new-token", action="store_true", help="generate a device token and its sha256")
    a = ap.parse_args()
    if a.new_token:
        tok = secrets.token_urlsafe(32)
        print(f"token (store on the deck as secret gateway_token:<id>): {tok}\nsha256 (put in the gateway config): {sha256_hex(tok)}")
        return 0
    if not a.config:
        ap.error("--config is required")
    with open(a.config, encoding="utf-8") as f:
        cfg = json.load(f)
    srv = serve(cfg)
    scheme = "https" if cfg.get("listen", {}).get("tls_cert") else "http"
    print(f"pcd-gateway {VERSION} listening on {scheme}://{srv.server_address[0]}:{srv.server_address[1]}", file=sys.stderr)
    if scheme == "http":
        print("WARNING: no TLS configured - tokens travel in clear text", file=sys.stderr)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
