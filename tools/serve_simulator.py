#!/usr/bin/env python3
"""Serve the web configurator locally in simulator mode (no device needed).

    python tools/serve_simulator.py            -> http://localhost:8765/?sim
Works on macOS, Windows and Linux (Python 3.8+, standard library only).
Browsers block ES modules on file:// URLs, so a tiny local server is required.
"""
import functools
import http.server
import os
import sys
import webbrowser

ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "web")
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8765


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, ".js": "text/javascript", ".woff2": "font/woff2"}

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


if __name__ == "__main__":
    handler = functools.partial(Handler, directory=ROOT)
    with http.server.ThreadingHTTPServer(("127.0.0.1", PORT), handler) as srv:
        url = f"http://localhost:{PORT}/?sim"
        print(f"Pocket Control Deck simulator: {url}  (Ctrl+C to stop)")
        if "--no-browser" not in sys.argv:
            webbrowser.open(url)
        srv.serve_forever()
