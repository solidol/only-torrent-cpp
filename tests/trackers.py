# +----------------------------------------------------------------+
# | EN  Runs announce checks using a local HTTP tracker fixture.   |
# | UK  Запускає перевірки звернень через локальний HTTP-трекер.    |
# +----------------------------------------------------------------+
import hashlib
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import subprocess
import sys
import tempfile
import threading


class Tracker(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/announce?fixture=success&"):
            payload = b"d8:intervali120e5:peers0:e"
        else:
            message = b"fixture rejected announce"
            payload = b"d14:failure reason" + bstring(message) + b"e"
        self.send_response(200)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, *_):
        pass


def bstring(value):
    return str(len(value)).encode() + b":" + value


def create_torrent(path, url):
    path.write_bytes(b"d8:announce" + bstring(url.encode()) +
                     b"4:infod6:lengthi1e4:name" + bstring(path.stem.encode()) +
                     b"12:piece lengthi16384e6:pieces" + bstring(hashlib.sha1(b"x").digest()) +
                     b"7:privatei1eee")


def main():
    probe, runtime = (Path(argument).resolve() for argument in sys.argv[1:])
    env = dict(os.environ, PATH=str(runtime) + os.pathsep + os.environ["PATH"])
    with tempfile.TemporaryDirectory(prefix="otorrent-trackers-") as folder:
        root = Path(folder)
        with ThreadingHTTPServer(("127.0.0.1", 0), Tracker) as server:
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                base = f"http://127.0.0.1:{server.server_port}"
                good, bad = root / "good.torrent", root / "bad.torrent"
                # Upstream SSRF mitigation requires /announce on loopback.
                create_torrent(good, base + "/announce?fixture=success")
                create_torrent(bad, base + "/announce?fixture=failure")
                subprocess.run([probe, good, bad, root], env=env, check=True, timeout=30)
            finally:
                server.shutdown()
                thread.join()


if __name__ == "__main__":
    main()
