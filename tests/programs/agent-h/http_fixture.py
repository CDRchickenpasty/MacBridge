#!/usr/bin/env python3
"""Loopback HTTP fixture for the agent H NSURLSession test (Wave 3).

Usage: python3 http_fixture.py PORTFILE

Binds 127.0.0.1:0, writes the chosen port to PORTFILE, and serves:
  GET/HEAD /agent-h-ok   -> 200, body "agent-h-ok", X-Agent-H: yes
  POST     /agent-h-post -> 200, echoes the request body
  anything else          -> 404
"""
import http.server
import os
import sys

BODY = b"agent-h-ok"


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, body, head=False):
        self.send_response(code)
        self.send_header("Content-Type", "text/plain")
        self.send_header("X-Agent-H", "yes")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        if not head and body:
            self.wfile.write(body)
        self.close_connection = True

    def do_GET(self):
        if self.path == "/agent-h-ok":
            self._send(200, BODY)
        else:
            self._send(404, b"not found")

    def do_HEAD(self):
        if self.path == "/agent-h-ok":
            self._send(200, BODY, head=True)
        else:
            self._send(404, b"not found", head=True)

    def do_POST(self):
        try:
            n = int(self.headers.get("Content-Length", "0") or "0")
        except ValueError:
            n = 0
        body = self.rfile.read(n) if n > 0 else b""
        if self.path == "/agent-h-post":
            self._send(200, body)
        else:
            self._send(404, b"not found")


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: http_fixture.py PORTFILE")
    portfile = sys.argv[1]
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    tmp = portfile + ".tmp"
    with open(tmp, "w", encoding="ascii") as f:
        f.write(str(port))
    os.replace(tmp, portfile)
    srv.serve_forever()


if __name__ == "__main__":
    main()
