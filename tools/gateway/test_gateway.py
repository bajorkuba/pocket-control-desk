"""Tests for the command gateway (python -m unittest discover -s tools/gateway)."""
import http.client
import json
import socket
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import pcd_gateway as g

TOKEN = "test-token-123"


class Backend(BaseHTTPRequestHandler):
    calls = []

    def log_message(self, *a):
        pass

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        Backend.calls.append((self.path, self.rfile.read(n), dict(self.headers)))
        self.send_response(200)
        self.send_header("Content-Length", "2")
        self.end_headers()
        self.wfile.write(b"{}")


class GatewayTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.backend = ThreadingHTTPServer(("127.0.0.1", 0), Backend)
        threading.Thread(target=cls.backend.serve_forever, daemon=True).start()
        bport = cls.backend.server_address[1]
        cls.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        cls.udp.bind(("127.0.0.1", 0))
        cls.udp.settimeout(2)
        cfg = {
            "max_skew_s": 30,
            "rate_limit_per_min": 5,
            "devices": {"foh": {"token_sha256": g.sha256_hex(TOKEN), "allow": ["blackout", "cue", "lights"]}},
            "commands": {
                "blackout": {"type": "companion", "url": f"http://127.0.0.1:{bport}/api/location/1/1/0/press"},
                "lights": {"type": "http", "url": f"http://127.0.0.1:{bport}/lights", "body": {"level": 40}},
                "cue": {"type": "osc", "host": "127.0.0.1", "port": cls.udp.getsockname()[1], "address": "/cue", "args": [1]},
                "secret": {"type": "http", "url": f"http://127.0.0.1:{bport}/nope"},
            },
        }
        cls.audit = []
        cls.srv = g.serve(cfg, "127.0.0.1", 0)
        cls.srv.RequestHandlerClass  # noqa: B018
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()
        cls.port = cls.srv.server_address[1]
        cls.rid = 0

    @classmethod
    def tearDownClass(cls):
        cls.srv.shutdown()
        cls.backend.shutdown()
        cls.udp.close()

    def post(self, cmd, token=TOKEN, device="foh", ts=None, rid=None):
        GatewayTest.rid += 1
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        h = {"Authorization": f"Bearer {token}", "X-PCD-Device": device,
             "X-PCD-Timestamp": str(int(time.time() if ts is None else ts)),
             "X-PCD-Request-Id": rid or f"r{GatewayTest.rid}"}
        c.request("POST", f"/v1/commands/{cmd}", body=b"{}", headers=h)
        r = c.getresponse()
        return r.status, json.loads(r.read())

    def test_allowed_command_reaches_backend(self):
        Backend.calls.clear()
        status, body = self.post("blackout")
        self.assertEqual(status, 200, body)
        self.assertEqual(Backend.calls[0][0], "/api/location/1/1/0/press")

    def test_http_body(self):
        Backend.calls.clear()
        status, _ = self.post("lights")
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(Backend.calls[0][1]), {"level": 40})

    def test_osc(self):
        status, _ = self.post("cue")
        self.assertEqual(status, 200)
        pkt, _ = self.udp.recvfrom(256)
        self.assertEqual(pkt, g.osc_message("/cue", [1]))
        self.assertEqual(pkt, b"/cue\x00\x00\x00\x00,i\x00\x00\x00\x00\x00\x01")

    def test_bad_token_and_unknown_device(self):
        self.assertEqual(self.post("blackout", token="wrong")[0], 401)
        self.assertEqual(self.post("blackout", device="other")[0], 401)

    def test_not_allowed(self):
        self.assertEqual(self.post("secret")[0], 403)

    def test_replay_and_stale(self):
        self.assertEqual(self.post("blackout", rid="same-1")[0], 200)
        self.assertEqual(self.post("blackout", rid="same-1")[0], 409)
        self.assertEqual(self.post("blackout", ts=time.time() - 3600)[0], 400)

    def test_health(self):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        c.request("GET", "/v1/health")
        self.assertEqual(c.getresponse().status, 200)


class RateLimitTest(unittest.TestCase):
    def test_rate_limit(self):
        gw = g.Gateway({"rate_limit_per_min": 2, "max_skew_s": 0,
                        "devices": {"d": {"token_sha256": g.sha256_hex("t"), "allow": ["x"]}},
                        "commands": {"x": {"type": "osc", "host": "127.0.0.1", "port": 9, "address": "/x"}}}, audit=lambda r: None)
        h = lambda i: {"authorization": "Bearer t", "x-pcd-device": "d", "x-pcd-request-id": str(i)}
        self.assertEqual(gw.check("x", h(1))[0], 200)
        self.assertEqual(gw.check("x", h(2))[0], 200)
        self.assertEqual(gw.check("x", h(3))[0], 429)

    def test_config_validation(self):
        with self.assertRaises(ValueError):
            g.Gateway({"commands": {"x": {"type": "shell", "cmd": "rm -rf /"}}})


if __name__ == "__main__":
    unittest.main()
