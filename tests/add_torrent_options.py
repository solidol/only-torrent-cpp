# +--------------------------------------------------------------+
# | EN  Tests folder selection, task options and transfer tiers.   |
# | UK  Перевіряє вибір папок, параметри та рівні завантаження.     |
# +--------------------------------------------------------------+
import ctypes as c
from hashlib import sha1
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile

from interface_audit import USER, ListItem, child, close, command, control_id, popup, remote_message, set_text, tap, wait_for
from task_import import encode


def item_state(pid, tree, item, state=None):
    record = (c.c_byte * 80)()
    struct.pack_into("<I", record, 0, 8)
    struct.pack_into("<QII", record, 8, item, state or 0, 0xf020)
    assert remote_message(pid, tree, 0x113e if state is None else 0x113f, 0, record, read=True)
    return struct.unpack_from("<I", record, 16)[0]


def receive(sock, length):
    data = bytearray()
    while len(data) < length:
        part = sock.recv(length - len(data))
        assert part, "Peer disconnected"
        data.extend(part)
    return bytes(data)


def peer_requests(port, info_hash, pieces):
    def connect():
        try:
            peer = socket.create_connection(("127.0.0.1", port), timeout=2)
        except OSError:
            return None
        try:
            peer.sendall(b"\x13BitTorrent protocol" + bytes(8) + info_hash + b"-OTTEST-" + os.urandom(12))
            assert receive(peer, 68).startswith(b"\x13BitTorrent protocol")
            # The fixture has both wanted pieces and lacks the excluded one.
            peer.sendall(b"\x00\x00\x00\x02\x05\xc0\x00\x00\x00\x01\x01")
            peer.settimeout(15)
            return peer
        except OSError:
            peer.close()
            return None

    with wait_for(connect, "Peer handshake failed", 15) as peer:
        for expected in (1, 0):
            while True:
                length, = struct.unpack(">I", receive(peer, 4))
                if not length:
                    continue
                request = receive(peer, length)
                if request[0] == 6:
                    break
            index, offset, length = struct.unpack(">III", request[1:])
            assert index == expected, (expected, index)
            print(f"Requested piece {index}", flush=True)
            block = pieces[index][offset:offset + length]
            peer.sendall(struct.pack(">IBII", len(block) + 9, 7, index, offset) + block)


def run(exe, root):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
    profile = root / "profile"
    profile.mkdir()
    (profile / "settings.json").write_text(json.dumps({
        "interfaceLanguage": "en-US", "listenPort": port, "enableDht": 0,
    }), encoding="utf8")
    pieces = [bytes([i+1]) * 16384 for i in range(3)]
    info = {b"name": b"bundle", b"piece length": 16384,
            b"pieces": b"".join(sha1(piece).digest() for piece in pieces),
            b"files": [{b"length": 16384, b"path": name} for name in
                         ([b"alpha", b"a.bin"], [b"alpha", b"b.bin"], [b"omit", b"c.bin"])]}
    fixture = root / "bundle.torrent"
    fixture.write_bytes(encode({b"info": info}))
    process = subprocess.Popen([exe, fixture], cwd=root, env=dict(os.environ, OT_PROFILE_DIR=str(profile)))
    try:
        pid = process.pid
        form = "FormAddTorrent"
        window = popup(pid, "en-US", form)
        tree = child(window, form, "TreeTorrentFiles")
        folder = USER.SendMessageW(tree, 0x110a, 0, 0)
        assert folder and item_state(pid, tree, folder) & 0x20 == 0
        USER.SendMessageW(tree, 0x1102, 2, folder)
        alpha = USER.SendMessageW(tree, 0x110a, 4, folder)
        omit = USER.SendMessageW(tree, 0x110a, 1, alpha)
        assert alpha and omit
        assert item_state(pid, tree, alpha) & 0xf000 == 0x2000
        item_state(pid, tree, omit, 0x1000)
        USER.SendMessageW(tree, 0x1102, 2, alpha)
        first = USER.SendMessageW(tree, 0x110a, 4, alpha)
        second = USER.SendMessageW(tree, 0x110a, 1, first)
        combo = child(window, form, "ComboFilePriority")
        assert first and second and USER.IsWindowVisible(combo)
        for item, choice in ((alpha, 0), (second, 4)):
            USER.SendMessageW(tree, 0x110b, 9, item)
            USER.SendMessageW(combo, 0x14e, choice, 0)
            USER.SendMessageW(window, 0x111, control_id(form, "ComboFilePriority") | (1 << 16), combo)
        USER.SendMessageW(child(window, form, "CheckBoxTaskPex"), 0xf1, 0, 0)
        set_text(child(window, form, "MemoTrackers"), "http://127.0.0.1:1/announce")
        set_text(child(window, form, "ComboBoxFolder"), str(root))
        command(window, form, "ButtonDownloadLater")
        task = profile / "Tasks/1.json"
        wait_for(task.is_file, "Task did not save")
        saved = json.loads(task.read_text(encoding="utf8"))
        assert saved["filePriorities"] == [1, 7, 0] and not saved["running"], saved
        assert saved["disablePex"] and saved["overrideTrackers"] and saved["trackers"], saved
        main = popup(pid, "en-US", "FormMain")
        jobs = child(main, "FormMain", "ListViewTorrents")
        remote_message(pid, jobs, 0x102b, 0, ListItem(0, 0, 0, 2, 2))
        command(main, "FormMain", "ToolButtonStart")
        from network_preferences import state_image
        wait_for(lambda: state_image(pid, jobs, 4) == 11, "Torrent did not start", 15)
        peer_requests(port, sha1(encode(info)).digest(), pieces)
        close(main)
        assert process.wait(timeout=15) in (0, 1)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="otorrent-task-options-") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
    print("Collapsed folder tree, subtree selection, task options, paused creation and priority order passed.")
