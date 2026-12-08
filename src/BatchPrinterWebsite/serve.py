#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Preview the built site: python serve.py (Python 3.6+, no dependencies)."""
import argparse
from http.server import SimpleHTTPRequestHandler, HTTPServer
from socketserver import ThreadingMixIn
from pathlib import Path
import os

OUT = Path(__file__).resolve().parent / 'cache' / 'dist'


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header('X-Content-Type-Options', 'nosniff')
        if '/releases/' in self.path and self.path.endswith('.exe'):
            self.send_header('Content-Disposition', 'attachment')
        self.send_header('Cache-Control', 'no-cache')
        super().end_headers()

    def send_error(self, code, message=None, explain=None):
        if code == 404:
            content = (OUT / '404.html').read_bytes()
            self.send_response(404)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(content)))
            self.end_headers()
            if self.command != 'HEAD':
                self.wfile.write(content)
        else:
            super().send_error(code, message, explain)


class Server(ThreadingMixIn, HTTPServer):
    daemon_threads = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=4173)
    args = parser.parse_args()
    if not (OUT / 'index.html').exists():
        raise SystemExit('Run python build.py first.')
    os.chdir(str(OUT))
    server = Server(('127.0.0.1', args.port), Handler)
    print('Local: http://127.0.0.1:{}/'.format(args.port), flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == '__main__':
    main()
