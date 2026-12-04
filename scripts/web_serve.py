"""Serve the project on localhost, for the AudioWorklet and Web MIDI of web/.

Usage: python3 scripts/web_serve.py [PORT]   (make web-serve PORT=...)
"""
import errno
import functools
import http.server
import sys
from pathlib import Path


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".js": "text/javascript", ".wasm": "application/wasm"}

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


root = Path(__file__).resolve().parents[1]
port = int(sys.argv[1]) if len(sys.argv) > 1 else 8090
try:
    server = http.server.ThreadingHTTPServer(("127.0.0.1", port),
                                             functools.partial(Handler, directory=str(root)))
except OSError as e:
    if e.errno == errno.EADDRINUSE:
        sys.exit(f"Port {port} is already in use (another server, or a web-serve still running).\n"
                 f"Open http://127.0.0.1:{port}/web/ if it is this project, or pick another port: "
                 f"make web-serve PORT={port + 1}")
    raise
with server:
    print(f"FableSynth WT-1: http://127.0.0.1:{port}/web/", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
