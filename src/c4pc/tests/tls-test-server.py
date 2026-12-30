#!/usr/bin/env python3
# src/c4pc/tests/tls-test-server.py PORT DIR [CERT KEY]: test-tls's web server
# (docs/c4ix-tls.md). With CERT and KEY it speaks https (TLS 1.2, the host's
# OpenSSL defaults: X25519 first), else plain http. It serves DIR's files,
# and:
#   /chunked/N        N bytes ('a'..'z' repeated) as chunks of 1000
#   /redirect/N?to=U  302 to U, padded with N x's in a query so the
#                     Location line is long (GitHub's are 700+ characters)
#   /status/N         an empty answer with status N
#   /gzip/N           /chunked/N's bytes, gzip-encoded when the request takes
#                     gzip (Content-Encoding), else plain; /deflate/N the same
#                     with deflate (zlib's format)
#   POST /echo        "posted N bytes: " and the first 60 of them
# Each answer closes the connection. The log goes to stderr.
import gzip, http.server, os, socketserver, ssl, sys, urllib.parse, zlib

port, root = int(sys.argv[1]), sys.argv[2]
cert = sys.argv[3] if len(sys.argv) > 4 else None
key = sys.argv[4] if len(sys.argv) > 4 else None

class H(http.server.SimpleHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def __init__(self, *a, **k):
        super().__init__(*a, directory=root, **k)

    def end_headers(self):
        self.send_header('Connection', 'close')
        super().end_headers()

    def do_GET(self):
        self.close_connection = True
        u = urllib.parse.urlparse(self.path)
        parts = u.path.strip('/').split('/')
        if parts[0] == 'chunked' and len(parts) == 2:
            n = int(parts[1])
            body = bytes(ord('a') + i % 26 for i in range(n))
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Transfer-Encoding', 'chunked')
            self.end_headers()
            for i in range(0, n, 1000):
                c = body[i:i + 1000]
                self.wfile.write(b'%x\r\n' % len(c) + c + b'\r\n')
            self.wfile.write(b'0\r\n\r\n')
            return
        if parts[0] in ('gzip', 'deflate') and len(parts) == 2:
            n = int(parts[1])
            body = bytes(ord('a') + i % 26 for i in range(n))
            enc = parts[0] if parts[0] in self.headers.get('Accept-Encoding', '') else None
            if enc == 'gzip':
                body = gzip.compress(body, mtime=0)
            elif enc == 'deflate':
                body = zlib.compress(body)
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            if enc:
                self.send_header('Content-Encoding', enc)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if parts[0] == 'redirect' and len(parts) == 2:
            to = urllib.parse.parse_qs(u.query).get('to', ['/'])[0]
            pad = 'x' * int(parts[1])
            loc = to + ('&' if '?' in to else '?') + 'pad=' + pad
            self.send_response(302)
            self.send_header('Location', loc)
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        if parts[0] == 'status' and len(parts) == 2:
            self.send_response(int(parts[1]))
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        super().do_GET()

    def do_POST(self):
        self.close_connection = True
        data = self.rfile.read(int(self.headers.get('Content-Length', '0')))
        if self.path != '/echo':
            self.send_error(404)
            return
        body = b'posted %d bytes: ' % len(data) + data[:60] + b'\n'
        self.send_response(200)
        self.send_header('Content-Type', 'text/plain')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

srv = S(('127.0.0.1', port), H)
if cert:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(cert, key)
    # the client's order of ciphers, not ours: fetch's (ChaCha20 first) wins
    ctx.options &= ~ssl.OP_CIPHER_SERVER_PREFERENCE
    # each connection's handshake in its own thread, not in accept(): a
    # client that refuses the certificate must not hold up the next one
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True, do_handshake_on_connect=False)
print('tls-test-server: %s on %d' % ('https' if cert else 'http', port), file=sys.stderr, flush=True)
srv.serve_forever()
