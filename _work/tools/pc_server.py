"""Minimal companion PC server.

Stage 1: connectivity.
    GET  /ping    -> {"ok": true, ...}
Stage 2: audio upload.
    POST /upload  body = raw WAV (44-byte header + 16 kHz/16-bit/mono PCM)
                  -> {"ok": true, "bytes": N, "ms": M, "file": "...", "frames": F}

Uploads land in <project>/_work/captures/uploads/upload-<timestamp>.wav

Run:  python pc_server.py --port 8000
"""
import argparse
import json
import os
import socket
import struct
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DEFAULT_UPLOAD_DIR = os.path.abspath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "captures", "uploads"))


class Handler(BaseHTTPRequestHandler):
    server_version = "CompanionPC/0.2"
    upload_dir = DEFAULT_UPLOAD_DIR

    def _json(self, payload, status=200):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.startswith("/ping"):
            self._json({
                "ok": True,
                "server": "companion-pc",
                "time": time.strftime("%Y-%m-%dT%H:%M:%S"),
                "client": self.client_address[0],
            })
            return
        self._json({"ok": False, "error": "unknown path", "path": self.path}, 404)

    def do_POST(self):
        if not self.path.startswith("/upload"):
            self._json({"ok": False, "error": "unknown path", "path": self.path}, 404)
            return

        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            self._json({"ok": False, "error": "bad Content-Length"}, 400)
            return
        if length <= 44:
            self._json({"ok": False, "error": "body too short", "bytes": length}, 400)
            return

        started = time.time()
        body = b""
        while len(body) < length:
            chunk = self.rfile.read(min(65536, length - len(body)))
            if not chunk:
                break
            body += chunk
        elapsed_ms = int((time.time() - started) * 1000)

        if len(body) != length:
            self._json({"ok": False, "error": "truncated body",
                        "expected": length, "received": len(body)}, 400)
            return

        riff, wave = body[0:4], body[8:12]
        if riff != b"RIFF" or wave != b"WAVE":
            self._json({"ok": False, "error": "not a RIFF/WAVE body"}, 400)
            return

        audio_format, channels, sample_rate, _, _, bits = struct.unpack("<HHIIHH", body[20:36])
        frames = struct.unpack("<I", body[40:44])[0] // 2

        os.makedirs(self.upload_dir, exist_ok=True)
        name = "upload-%s.wav" % time.strftime("%Y%m%d-%H%M%S")
        path = os.path.join(self.upload_dir, name)
        with open(path, "wb") as fh:
            fh.write(body)

        payload = {
            "ok": True,
            "bytes": len(body),
            "ms": elapsed_ms,
            "frames": frames,
            "seconds": round(frames / float(sample_rate), 3) if sample_rate else None,
            "format": {"audio_format": audio_format, "channels": channels,
                       "sample_rate": sample_rate, "bits": bits},
            "file": path,
        }
        print("[%s] upload %d bytes (%d frames) -> %s in %d ms"
              % (time.strftime("%H:%M:%S"), len(body), frames, path, elapsed_ms), flush=True)
        self._json(payload)

    def log_message(self, fmt, *args):
        print("[%s] %s" % (time.strftime("%H:%M:%S"), fmt % args), flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--upload-dir", default=DEFAULT_UPLOAD_DIR)
    args = ap.parse_args()

    Handler.upload_dir = os.path.abspath(args.upload_dir)
    os.makedirs(Handler.upload_dir, exist_ok=True)

    host = socket.gethostbyname(socket.gethostname())
    httpd = ThreadingHTTPServer(("0.0.0.0", args.port), Handler)
    print("companion PC server listening on 0.0.0.0:%d (LAN ip %s, uploads -> %s)"
          % (args.port, host, Handler.upload_dir), flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()


if __name__ == "__main__":
    main()
