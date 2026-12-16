#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Serve a folder of SWFs as a network library for testing: an nginx-style index, this PC only unless told otherwise.
# usage: python tools/serve.py <folder> [port] [address]
import functools, html, io, os, sys, time, urllib.parse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

class Index(SimpleHTTPRequestHandler):
    def list_directory(self, path):
        rows = ['<a href="../">../</a>']
        for e in sorted(os.scandir(path), key=lambda e: (not e.is_dir(), e.name.lower())):
            name = e.name + ('/' if e.is_dir() else '')
            s = e.stat()
            date = time.strftime('%d-%b-%Y %H:%M', time.gmtime(s.st_mtime))
            size = '-' if e.is_dir() else str(s.st_size)
            rows.append('<a href="%s">%s</a>   %s   %s' % (urllib.parse.quote(name), html.escape(name), date, size))
        body = ('<html><body><pre>\n%s\n</pre></body></html>\n' % '\n'.join(rows)).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        return io.BytesIO(body)

folder = sys.argv[1]
port = int(sys.argv[2]) if len(sys.argv) > 2 else 8088
address = sys.argv[3] if len(sys.argv) > 3 else '127.0.0.1'
print('serving %s on http://%s:%d/' % (folder, address, port), flush=True)
ThreadingHTTPServer((address, port), functools.partial(Index, directory=folder)).serve_forever()
