#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Small local HTTPS fixture for verified-download redirect policy tests."""

import http.server
import ssl
import sys
import threading

PAYLOAD = b"verified archive bytes\n"


class QuietHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, _format, *_args):
        pass


def make_http_handler():
    class HttpHandler(QuietHandler):
        def do_GET(self):
            if self.path == "/redirect":
                self.send_response(302)
                self.send_header("Location", "http://127.0.0.1:%d/payload" % self.server.server_port)
                self.end_headers()
            elif self.path == "/payload":
                self.send_response(200)
                self.send_header("Content-Length", str(len(PAYLOAD)))
                self.end_headers()
                self.wfile.write(PAYLOAD)
            else:
                self.send_error(404)

    return HttpHandler


class HttpsHandler(QuietHandler):
    def do_GET(self):
        if self.path == "/downgrade":
            self.send_response(302)
            self.send_header(
                "Location",
                "http://127.0.0.1:%d/payload" % self.server.http_port,
            )
            self.end_headers()
        elif self.path == "/valid":
            self.send_response(200)
            self.send_header("Content-Length", str(len(PAYLOAD)))
            self.end_headers()
            self.wfile.write(PAYLOAD)
        else:
            self.send_error(404)


def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: pkg_download_https_server.py CERT KEY PORT_FILE")
    cert, key, port_file = sys.argv[1:]
    http_server = http.server.ThreadingHTTPServer(
        ("127.0.0.1", 0), make_http_handler()
    )
    https_server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), HttpsHandler)
    https_server.http_port = http_server.server_port
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certfile=cert, keyfile=key)
    https_server.socket = context.wrap_socket(https_server.socket, server_side=True)
    for server in (http_server, https_server):
        threading.Thread(target=server.serve_forever, daemon=True).start()
    with open(port_file, "w", encoding="ascii") as ports:
        ports.write("%d %d\n" % (https_server.server_port, http_server.server_port))
        ports.flush()
    threading.Event().wait()


if __name__ == "__main__":
    main()
