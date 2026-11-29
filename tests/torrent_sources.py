# +----------------------------------------------------------------------+
# | EN  Tests URL acquisition and watched folders in isolated profiles.  |
# | UK  Перевіряє додавання за URL і автопідхоплення в окремих профілях.   |
# +----------------------------------------------------------------------+
from functools import partial
from hashlib import sha1
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import socket
from pathlib import Path
import subprocess
import sys
import tempfile
from threading import Thread

from interface_audit import (CATALOGS, USER, caption, child, close, command, control_id, owned,
                             popup, set_text, wait_for)
from task_import import encode, torrent


def run(executable, root):
    web = root / "web"
    download = root / "download"
    profile = root / "profile"
    watch = root / "watch"
    for folder in (web, download, profile, watch):
        folder.mkdir()
    torrent(web, "http-fixture")
    torrent(watch, "watch-fixture")
    (profile / "settings.json").write_text(json.dumps({
        "interfaceLanguage": "en-US", "downloadFolder": str(download),
        "watchEnabled": True, "watchFolder": str(watch), "startOnAdd": False,
    }), encoding="utf-8")
    env = dict(os.environ, OT_PROFILE_DIR=str(profile))
    handler = partial(SimpleHTTPRequestHandler, directory=web)
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        process = subprocess.Popen([executable], cwd=root, env=env)
        try:
            main = popup(process.pid, "en-US", "FormMain")
            jobs = child(main, "FormMain", "ListViewTorrents")
            wait_for(lambda: USER.SendMessageW(jobs, 0x1004, 0, 0) == 1, "Watch folder did not add a task")
            command(main, "FormMain", "MenuItemAddLink")
            link = popup(process.pid, "en-US", "FormAddLink")
            set_text(child(link, "FormAddLink", "EditLink"),
                     f"http://127.0.0.1:{server.server_port}/http-fixture.torrent")
            command(link, "FormAddLink", "ButtonFetch")
            dialog = popup(process.pid, "en-US", "FormAddTorrent")
            form = "FormAddTorrent"
            set_text(child(dialog, form, "EditSubfolder"), "renamed")
            limits = child(dialog, form, "CheckBoxTaskLimits")
            USER.SendMessageW(limits, 0xf1, 1, 0)
            USER.SendMessageW(dialog, 0x111, control_id(form, "CheckBoxTaskLimits"), limits)
            set_text(child(dialog, form, "EditDownloadLimit"), "17")
            command(dialog, form, "ButtonDownloadLater")
            wait_for(lambda: USER.SendMessageW(jobs, 0x1004, 0, 0) == 2, "HTTP torrent did not add")
            alternate = subprocess.Popen([executable, "magnet:?xt=urn:btih:" + "1" * 40], cwd=root, env=env)
            assert alternate.wait(timeout=10) == 0, "Shell magnet did not reach the existing window"
            link = popup(process.pid, "en-US", "FormAddLink")
            command(link, "FormAddLink", "ButtonFetch")
            close(link)
            close(main)
            assert process.wait(timeout=15) in (0, 1)
            tasks = [json.loads(path.read_text(encoding="utf-8")) for path in (profile / "Tasks").glob("*.json")]
            assert len(tasks) == 2 and not any(task["running"] for task in tasks), tasks
            http = next(task for task in tasks if task["taskDownloadKiB"] == 17)
            assert {index: Path(path).as_posix() for index, path in http["renamedFiles"].items()} == {
                "0": "renamed/a.bin", "1": "renamed/b.bin"}, http
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
            server.shutdown()


def magnet_metadata(executable, root):
    seed_profile, target_profile = root / "seed-profile", root / "target-profile"
    seed_files, target_files = root / "seed-files", root / "target-files"
    for folder in (seed_profile, target_profile, seed_files, target_files):
        folder.mkdir()
    with socket.socket() as test:
        test.bind(("127.0.0.1", 0))
        port = test.getsockname()[1]
    payload = b"local test data"
    (seed_files / "magnet.bin").write_bytes(payload)
    info = {b"name": b"magnet.bin", b"length": len(payload), b"piece length": 16384,
            b"pieces": sha1(payload).digest()}
    torrent_path = root / "magnet.torrent"
    torrent_path.write_bytes(encode({b"info": info}))
    hash_text = sha1(encode(info)).hexdigest()
    for profile, folder, listen, show in (
        (seed_profile, seed_files, port, False), (target_profile, target_files, 6881, True)
    ):
        (profile / "settings.json").write_text(json.dumps({
            "interfaceLanguage": "en-US", "downloadFolder": str(folder),
            "showAddDialog": show, "listenPort": listen, "enableDht": 0,
        }), encoding="utf8")
    options = dict(cwd=root)
    processes = []
    try:
        seed = subprocess.Popen([executable, torrent_path],
                                env=dict(os.environ, OT_PROFILE_DIR=str(seed_profile)), **options)
        processes.append(seed)
        seed_window = popup(seed.pid, "en-US", "FormMain")
        wait_for(lambda: (seed_profile / "Tasks" / "1.json").is_file(), "Seeder did not add fixture")
        magnet = f"magnet:?xt=urn:btih:{hash_text}&x.pe=127.0.0.1:{port}"
        target = subprocess.Popen([executable, magnet],
                                  env=dict(os.environ, OT_PROFILE_DIR=str(target_profile)), **options)
        processes.append(target)
        link = popup(target.pid, "en-US", "FormAddLink")
        command(link, "FormAddLink", "ButtonFetch")
        dialog = wait_for(lambda: next((window for window in owned(target.pid)
                          if caption(window) == CATALOGS["en-US"]["form.FormAddTorrent.title"]), None),
                          "Magnet peer did not provide metadata", seconds=20)
        command(dialog, "FormAddTorrent", "ButtonDownloadLater")
        task = target_profile / "Tasks" / "1.json"
        wait_for(task.is_file, "Magnet task was not saved")
        assert json.loads(task.read_text(encoding="utf8"))["infoHash"] == hash_text
        close(popup(target.pid, "en-US", "FormMain"))
        close(seed_window)
        for process in processes:
            assert process.wait(timeout=15) in (0, 1)
    finally:
        for process in processes:
            if process.poll() is None:
                process.kill()
                process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="otorrent-sources-") as folder:
        executable = Path(sys.argv[1]).resolve()
        run(executable, Path(folder))
        magnet_metadata(executable, Path(folder))
        print("HTTP acquisition, watch folder, task options forwarding, magnet cancellation and local magnet metadata passed.")
