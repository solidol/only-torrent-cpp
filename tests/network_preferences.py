# +--------------------------------------------------------------+
# | EN  Exercises the network settings with local proxy servers. |
# | UK  Перевіряє мережеві параметри на локальних проксі.          |
# +--------------------------------------------------------------+
import ctypes as c
from hashlib import sha1
import json
import os
from pathlib import Path
import socket
import struct
from socketserver import StreamRequestHandler, ThreadingTCPServer
import subprocess
import sys
import tempfile
from threading import Event, Thread

from interface_audit import (ListItem, USER, child, close, command, control_id, popup,
                             remote_message, set_text, wait_for)
from task_import import encode


TRACKER = b"tracker-proxy-test.invalid"
RESPONSE = b"d8:intervali1800e5:peers0:e"


def state_image(pid, listview, column=0):
    # LVITEMW keeps the image index directly after the text buffer and length.
    # Allocate the full structure space for the receiving common control.
    item = (c.c_byte * 128)()
    struct.pack_into("<Iii", item, 0, 2, 0, column)  # LVIF_IMAGE, row zero
    if not remote_message(pid, listview, 0x104b, 0, item, read=True):
        return -1
    return struct.unpack_from("<i", item, 36)[0]


class Proxy(StreamRequestHandler):
    def handle(self):
        if self.server.socks:
            assert self.rfile.read(1) == b"\x05"
            methods = self.rfile.read(self.rfile.read(1)[0])
            assert 2 in methods
            self.wfile.write(b"\x05\x02")
            assert self.rfile.read(1) == b"\x01"
            assert self.rfile.read(self.rfile.read(1)[0]) == b"fixture-user"
            assert self.rfile.read(self.rfile.read(1)[0]) == b"fixture-password"
            self.wfile.write(b"\x01\x00")
            header = self.rfile.read(4)
            # libtorrent may also try a SOCKS5 UDP association.
            if header[1] != 1:
                return
            assert header == b"\x05\x01\x00\x03"
            assert self.rfile.read(self.rfile.read(1)[0]) == TRACKER
            assert self.rfile.read(2) == b"\x00\x50"
            self.wfile.write(b"\x05\x00\x00\x01\x7f\x00\x00\x01\x00\x50")
        first = self.rfile.readline()
        assert (b"GET /announce?" if self.server.socks else b"GET http://" + TRACKER + b"/announce?") in first, first
        while self.rfile.readline() not in (b"", b"\r\n"):
            pass
        self.wfile.write(b"HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                         str(len(RESPONSE)).encode() + b"\r\n\r\n" + RESPONSE)
        self.server.announce.set()


def free_port():
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        return listener.getsockname()[1]


def torrent(path):
    info = {b"name": b"proxy-data.bin", b"length": 1, b"piece length": 16384,
            b"private": 1, b"pieces": sha1(b"x").digest()}
    path.write_bytes(encode({b"announce": b"http://" + TRACKER + b"/announce", b"info": info}))


def proxy_test(exe, root, socks):
    root.mkdir()
    profile = root / "profile"
    profile.mkdir()
    source = root / "proxy.torrent"
    torrent(source)
    env = dict(os.environ, OT_PROFILE_DIR=str(profile))
    settings = profile / "settings.json"
    settings.write_text(json.dumps(dict(interfaceLanguage="en-US", listenPort=free_port(),
                                        enableDht=0, downloadFolder=str(root), showAddDialog=False)))
    with ThreadingTCPServer(("127.0.0.1", 0), Proxy) as server:
        server.socks, server.announce = socks, Event()
        server.daemon_threads = True
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        process = subprocess.Popen([exe], env=env, cwd=root)
        try:
            window = popup(process.pid, "en-US", "FormMain")
            command(window, "FormMain", "MenuItemPreferences")
            dialog = popup(process.pid, "en-US", "FormPreferences")
            form = "FormPreferences"
            combo = child(dialog, form, "ComboBoxProxyType")
            USER.SendMessageW(combo, 0x14e, 1 if socks else 2, 0)
            USER.SendMessageW(dialog, 0x111, control_id(form, "ComboBoxProxyType") | (1 << 16), combo)
            values = {"EditProxyHost": "127.0.0.1", "EditProxyPort": str(server.server_address[1]),
                      "EditConnections": "7", "EditActiveDownloads": "2"}
            if socks:
                values.update(EditProxyUser="fixture-user", EditProxyPassword="fixture-password")
            for key, value in values.items():
                set_text(child(dialog, form, key), value)
            command(dialog, form, "ButtonOk")
            wait_for(lambda: not USER.IsWindowVisible(dialog), "Preferences did not apply")
            saved = json.loads(settings.read_text(encoding="utf8"))
            assert (saved["activeTaskLimit"], saved["activeDownloadLimit"]) == (7, 2)
            if socks:
                assert saved["proxyPassword"] and "fixture-password" not in settings.read_text(encoding="utf8")
            close(window)
            process.wait(timeout=15)
            process = subprocess.Popen([exe, source], env=env, cwd=root)
            window = popup(process.pid, "en-US", "FormMain")
            assert server.announce.wait(25), "Tracker request did not reach the proxy"
            jobs = child(window, "FormMain", "ListViewTorrents")
            assert state_image(process.pid, jobs) == 2
            wait_for(lambda: state_image(process.pid, jobs, 4) == 11, "Download status image is missing")
            remote_message(process.pid, jobs, 0x102b, 0, ListItem(0, 0, 0, 2, 2))
            command(window, "FormMain", "ToolButtonPause")
            wait_for(lambda: state_image(process.pid, jobs) == 3, "Pause icon did not replace play")
            wait_for(lambda: state_image(process.pid, jobs, 4) == 3, "Paused status image is missing")
            close(window)
            process.wait(timeout=15)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
            server.shutdown()


def dht_test(exe, root):
    root.mkdir()
    settings = root / "settings.json"
    cache = root / "dht.state"
    env = dict(os.environ, OT_PROFILE_DIR=str(root))

    def cycle(enabled):
        settings.write_text(json.dumps(dict(interfaceLanguage="en-US", listenPort=free_port(),
                                            enableDht=int(enabled), dhtBootstrapNodes="")))
        process = subprocess.Popen([exe], env=env, cwd=root)
        try:
            window = popup(process.pid, "en-US", "FormMain")
            close(window)
            assert process.wait(timeout=15) in (0, 1)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()

    cache.write_bytes(b"invalid bencode")
    cycle(True)
    saved = cache.read_bytes()
    assert b"dht state" in saved and b"node-id" in saved and b"settings" not in saved, saved
    cycle(False)
    assert cache.read_bytes() == saved
    cycle(True)
    assert b"node-id" in cache.read_bytes()


if __name__ == "__main__":
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="otorrent-network-") as folder:
        root = Path(folder)
        proxy_test(exe, root / "http", False)
        proxy_test(exe, root / "socks", True)
        dht_test(exe, root / "dht")
    print("HTTP and authenticated SOCKS5 tracker proxies, remote DNS, persisted queue limits and DHT cache recovery passed.")
