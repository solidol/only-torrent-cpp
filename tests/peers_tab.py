# +----------------------------------------------------------------+
# | EN  Tests the Peers page with a real local BitTorrent session. |
# | UK  Перевіряє вкладку «Піри» з локальним з'єднанням BitTorrent.  |
# +----------------------------------------------------------------+
import ctypes as c
from hashlib import sha1
from ipaddress import ip_address
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile

from interface_audit import KERNEL, ListItem, USER, child, close, popup, remote_message, tap, wait_for
from task_import import encode
from network_preferences import state_image


def visible_peer(pid, listview):
    process = KERNEL.OpenProcess(0x38, False, pid)
    assert process
    address = KERNEL.VirtualAllocEx(process, None, 512, 0x3000, 4)
    assert address
    try:
        fields = []
        for column in range(4):
            item = (c.c_byte * 128)()
            struct.pack_into("<Iii", item, 0, 3, 0, column)
            struct.pack_into("<Qii", item, 24, address + 128, 100, -2)
            assert KERNEL.WriteProcessMemory(process, address, c.byref(item), len(item), None)
            assert USER.SendMessageW(listview, 0x104b, 0, address)
            assert KERNEL.ReadProcessMemory(process, address, c.byref(item), len(item), None)
            text = c.create_unicode_buffer(100)
            assert KERNEL.ReadProcessMemory(process, address + 128, c.byref(text), c.sizeof(text), None)
            fields.append((text.value, struct.unpack_from("<i", item, 36)[0]))
        return fields
    finally:
        KERNEL.VirtualFreeEx(process, address, 0, 0x8000)
        KERNEL.CloseHandle(process)


def check_data(directory):
    data = (directory / "countries.bin").read_bytes()
    magic, ipv4, ipv6 = struct.unpack_from("<4sII", data)
    assert magic == b"OTC1" and len(data) == 12 + ipv4 * 10 + ipv6 * 34
    codes = (directory / "flags.txt").read_text().splitlines()
    assert "UA" in codes and "US" in codes and len(codes) >= 240
    for address, size, count, offset in (
            ("8.8.8.8", 4, ipv4, 12), ("2001:4860:4860::8888", 16, ipv6, 12 + ipv4 * 10)):
        needle = ip_address(address).packed
        stride = size * 2 + 2
        assert any(data[i:i+size] <= needle <= data[i+size:i+size*2] and
                   data[i+size*2:i+stride].decode("ascii") in codes
                   for i in range(offset, offset + stride * count, stride)), address
    return codes.index("UA")


def run(executable, root, use_fixture, flag):
    if use_fixture:
        runtime = root / "app"
        shutil.copytree(executable.parent, runtime)
        executable = runtime / executable.name
        ip = ip_address("127.0.0.1").packed
        (runtime / "peer-countries/countries.bin").write_bytes(
            struct.pack("<4sII", b"OTC1", 1, 0) + ip + ip + b"UA")
    profile = root / "profile"
    profile.mkdir(parents=True)
    with socket.socket() as test:
        test.bind(("127.0.0.1", 0))
        port = test.getsockname()[1]
    payload = b"local payload"
    info = {b"name": b"peer.bin", b"length": len(payload), b"piece length": 16384,
            b"pieces": sha1(payload).digest(), b"private": 1}
    info_hash = sha1(encode(info)).digest()
    source = root / "peer.torrent"
    source.write_bytes(encode({b"info": info}))
    (root / "peer.bin").write_bytes(payload)
    (profile / "settings.json").write_text(json.dumps({
        "interfaceLanguage": "en-US", "listenPort": port, "enableDht": 0,
        "downloadFolder": str(root), "showAddDialog": False,
    }), encoding="utf8")
    process = subprocess.Popen([executable, source], cwd=root, env=dict(os.environ, OT_PROFILE_DIR=str(profile)))
    try:
        window = popup(process.pid, "en-US", "FormMain")
        jobs = child(window, "FormMain", "ListViewTorrents")
        wait_for(lambda: USER.SendMessageW(jobs, 0x1004, 0, 0) == 1, "Torrent row is missing")
        remote_message(process.pid, jobs, 0x102b, 0, ListItem(0, 0, 0, 2, 2))
        tabs = child(window, "FormMain", "PageControlDetails")
        for _ in range(5):
            tap(tabs, 0x27)
        peers = child(window, "FormMain", "ListViewPeers")
        wait_for(lambda: USER.IsWindowVisible(peers), "Peers page is hidden")
        assert USER.SendMessageW(peers, 0x1004, 0, 0) == 0
        wait_for(lambda: state_image(process.pid, jobs, 4) == 13, "Fixture did not start seeding", 20)
        def connect_peer():
            peer = None
            try:
                peer = socket.create_connection(("127.0.0.1", port), timeout=1)
                peer.sendall(b"\x13BitTorrent protocol" + bytes(8) + info_hash + b"-OTTEST-" + os.urandom(12))
                with peer.makefile("rb") as stream:
                    if stream.read(68).startswith(b"\x13BitTorrent protocol"):
                        return peer
            except OSError:
                pass
            if peer:
                peer.close()
            return None

        with wait_for(connect_peer, "Peer handshake failed", 12) as peer:
            wait_for(lambda: USER.SendMessageW(peers, 0x1004, 0, 0) == 1, "Connected peer missing", 10)
            entry = visible_peer(process.pid, peers)
            assert entry[0] == ("127.0.0.1", -2), entry
            assert entry[1] == (("UA", flag) if use_fixture else ("Unknown", -2)), entry
            assert all(text.endswith("KiB/s") for text, _ in entry[2:]), entry
            assert not use_fixture or USER.SendMessageW(peers, 0x1003, 1, 0), "Flag image list missing"
        wait_for(lambda: USER.SendMessageW(peers, 0x1004, 0, 0) == 0, "Disconnected peer still displayed", 10)
        close(window)
        assert process.wait(timeout=15) in (0, 1)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    flag = check_data(executable.parent / "peer-countries")
    with tempfile.TemporaryDirectory(prefix="otorrent-peers-") as folder:
        run(executable, Path(folder) / "unknown", False, flag)
        run(executable, Path(folder) / "flag", True, flag)
    print("Peers page, connected IP, country flag, unknown country, IPv4/IPv6 data and disconnect passed.")
