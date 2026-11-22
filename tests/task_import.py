# +------------------------------------------------------------------------+
# | EN  Exercises both import formats through the native dialog.          |
# | UK  Перевіряє обидва формати імпорту через нативний діалог.            |
# +------------------------------------------------------------------------+
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET

from interface_audit import ROOT, USER, child, close, command, control_id, popup, set_text, wait_for


def encode(value):
    if isinstance(value, int):
        return b"i" + str(value).encode() + b"e"
    if isinstance(value, bytes):
        return str(len(value)).encode() + b":" + value
    if isinstance(value, list):
        return b"l" + b"".join(map(encode, value)) + b"e"
    return b"d" + b"".join(encode(key) + encode(value[key]) for key in sorted(value)) + b"e"


def torrent(folder, name):
    info = {b"name": name.encode(), b"piece length": 16384, b"private": 1,
            b"pieces": hashlib.sha1(b"xy").digest(),
            b"files": [{b"length": 1, b"path": [b"a.bin"]}, {b"length": 1, b"path": [b"b.bin"]}]}
    (folder / f"{name}.torrent").write_bytes(encode({b"info": info}))
    return hashlib.sha1(encode(info)).digest()


def fixtures(root):
    bit, ut = root / "BitComet", root / "uTorrent"
    for folder in (bit, ut):
        (folder / "Torrents").mkdir(parents=True)
    bit_data, ut_data = root / "bit-files", root / "ut-files"
    bit_data.mkdir()
    ut_data.mkdir()
    (bit_data / "renamed.bin").write_bytes(b"x")
    (ut_data / "b.bin").write_bytes(b"y")
    bit_hash = torrent(bit / "Torrents", "bit")
    ut_hash = torrent(ut / "Torrents", "ut")
    document = ET.Element("BitComet")
    items = ET.SubElement(document, "Torrents")
    ET.SubElement(items, "Torrent", Torrent="bit.torrent", ShowName="BitComet task",
                  SaveLocation=str(bit_data), InfoHashHex=bit_hash.hex())
    ET.SubElement(items, "Torrent", Torrent="absent.torrent", ShowName="Missing torrent",
                  SaveLocation=str(bit_data))
    bit_manifest = bit / "Downloads.xml"
    ET.ElementTree(document).write(bit_manifest, encoding="utf-16", xml_declaration=True)
    detail = ET.Element("Torrent")
    filelist = ET.SubElement(detail, "FileList")
    ET.SubElement(filelist, "FileEntry", RelativePathName="renamed.bin", Priority="0", Size="1", StartAt="0")
    ET.SubElement(filelist, "FileEntry", RelativePathName="b.bin", Priority="-1", Size="1", StartAt="1")
    ET.SubElement(ET.SubElement(detail, "TrackerList"), "Tracker").text = "http://127.0.0.1:1/announce"
    ET.ElementTree(detail).write(bit / "Torrents/bit.xml", encoding="utf-8")
    ut_manifest = ut / "resume.dat"
    ut_manifest.write_bytes(encode({b"ut.torrent": {
        b"info": ut_hash, b"path": str(ut_data).encode("utf-8"), b"caption": b"uTorrent task",
        b"prio": b"\x00\x04", b"trackers": [b"udp://127.0.0.1:1/announce"]}}))
    return bit_manifest, ut_manifest


def run(root):
    manifests = fixtures(root)
    before = {path: hashlib.sha256(path.read_bytes()).digest() for path in root.rglob("*") if path.is_file()}
    profile = root / "profile"
    process = subprocess.Popen([ROOT / "out/Release/otorrent.exe"],
                               env=dict(os.environ, OT_PROFILE_DIR=str(profile)))
    try:
        main = popup(process.pid, "uk-UA", "FormMain")
        command(main, "FormMain", "MenuItemImport")
        dialog = popup(process.pid, "uk-UA", "FormImportTasks")
        form = "FormImportTasks"
        combo, source, listview, button = (child(dialog, form, name) for name in
                                           ("ComboBoxSource", "EditSource", "ListViewTasks", "ButtonImport"))
        for index, expected in enumerate((2, 1)):
            USER.SendMessageW(combo, 0x14e, index, 0)
            USER.SendMessageW(dialog, 0x111, control_id(form, "ComboBoxSource") | (1 << 16), combo)
            set_text(source, str(manifests[index]))
            command(dialog, form, "ButtonRead")
            wait_for(lambda: USER.SendMessageW(listview, 0x1004, 0, 0) == expected and
                     USER.IsWindowEnabled(button), "Import preview not ready")
            if index == 0:
                assert USER.SendMessageW(listview, 0x102c, 1, 0xf000) == 0x1000
            command(dialog, form, "ButtonImport")
            wait_for(lambda: len(list((profile / "Tasks").glob("*.json"))) == index + 1, "Task not persisted")
            wait_for(lambda: USER.IsWindowEnabled(child(dialog, form, "ButtonRead")), "Import did not finish")
        command(dialog, form, "ButtonRead")
        wait_for(lambda: USER.IsWindowEnabled(button), "Duplicate preview not ready")
        command(dialog, form, "ButtonImport")
        wait_for(lambda: not USER.IsWindowEnabled(button) and
                 USER.IsWindowEnabled(child(dialog, form, "ButtonRead")), "Duplicate pass did not finish")
        close(dialog)
        close(main)
        exit_code = process.wait(timeout=10)
        # WTL's frame posts WM_QUIT with status 1 on normal window closure.
        assert exit_code in (0, 1), f"Client exited with 0x{exit_code & 0xffffffff:08x}"
        tasks = [json.loads(path.read_text(encoding="utf-8")) for path in sorted((profile / "Tasks").glob("*.json"))]
        assert len(tasks) == 2 and all(not task["running"] for task in tasks), tasks
        assert [task["filePriorities"] for task in tasks] == [[4, 0], [0, 4]], tasks
        assert tasks[0]["renamedFiles"]["0"] == "renamed.bin", tasks
        assert tasks[1]["renamedFiles"]["1"] == "b.bin", tasks
        assert all(task["trackers"] for task in tasks), tasks
        assert all(hashlib.sha256(path.read_bytes()).digest() == digest for path, digest in before.items())
        process = subprocess.Popen([ROOT / "out/Release/otorrent.exe"],
                                   env=dict(os.environ, OT_PROFILE_DIR=str(profile)))
        main = popup(process.pid, "uk-UA", "FormMain")
        jobs = child(main, "FormMain", "ListViewTorrents")
        wait_for(lambda: USER.SendMessageW(jobs, 0x1004, 0, 0) == 2, "Imported tasks did not restore")
        close(main)
        assert process.wait(timeout=10) in (0, 1)
        print("BitComet and uTorrent imports passed: preview, selection, deduplication, read-only source and restart.")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="otorrent-import-") as folder:
        run(Path(folder))
