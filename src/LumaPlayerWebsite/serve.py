# -*- coding: utf-8 -*-
"""Local preview only. Never use this development server as production hosting."""
import argparse
import os
import webbrowser
from http.server import SimpleHTTPRequestHandler, HTTPServer
from socketserver import ThreadingMixIn
from pathlib import Path

ROOT = Path(__file__).resolve().parent
OUT = ROOT / 'cache' / 'site' / 'dist'


class Server(ThreadingMixIn, HTTPServer):
    daemon_threads = True


class Handler(SimpleHTTPRequestHandler):
    extensions_map = dict(SimpleHTTPRequestHandler.extensions_map, **{'.svg': 'image/svg+xml', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8'})

    def translate_path(self, path):
        # Reuse the standard URL normalization, including on Python 3.6.
        # Leave the working directory outside the generated site during rebuilds.
        normalized = super().translate_path(path)
        relative = os.path.relpath(normalized, os.getcwd())
        target = str(OUT / relative)
        return os.path.join(target, '') if normalized.endswith(os.sep) else target

    def send_response(self, code, message=None):
        self.status_code = code
        super().send_response(code, message)

    def send_error(self, code, message=None, explain=None):
        page = OUT / '404.html'
        if code == 404 and page.exists():
            body = page.read_bytes()
            self.send_response(404)
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            if self.command != 'HEAD':
                self.wfile.write(body)
        else:
            super().send_error(code, message, explain)

    def end_headers(self):
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Cache-Control', 'no-cache')
        if self.status_code == 200 and self.path.startswith('/packages/'):
            self.send_header('Content-Disposition', 'attachment')
        super().end_headers()

    def list_directory(self, path):
        self.send_error(404)
        return None


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=4180)
    parser.add_argument('--open', action='store_true', help='Open the browser after binding the port')
    args = parser.parse_args()
    if not (OUT / 'index.html').is_file():
        raise SystemExit('Run python build.py first.')
    server = Server(('127.0.0.1', args.port), Handler)
    url = 'http://127.0.0.1:{}/'.format(server.server_port)
    print('Local: ' + url, flush=True)
    try:
        if args.open:
            webbrowser.open(url)
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
