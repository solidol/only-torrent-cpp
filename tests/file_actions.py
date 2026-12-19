# +-----------------------------------------------------------+
# | EN  Exercises the Windows file commands in the Files tab. |
# | UK  Перевіряє системні команди файлів у вкладці «Файли».    |
# +-----------------------------------------------------------+
import ctypes as c
from ctypes import wintypes as w
from hashlib import sha1
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from interface_audit import USER, ListItem, caption, child, close, popup, remote_message, tap, wait_for, windows, window_class
from network_preferences import state_image
from task_import import encode


def menu(window, files, index):
    USER.SetForegroundWindow(window)
    USER.PostMessageW(window, 0x007b, files, -1)
    popup_menu = wait_for(lambda: next((handle for handle in windows()
        if window_class(handle) == "#32768" and USER.IsWindowVisible(handle)), None),
        "File context menu did not open")
    handle = USER.SendMessageW(popup_menu, 0x01e1, 0, 0)
    bounds = w.RECT()
    USER.GetMenuItemRect.argtypes = [w.HWND, w.HMENU, w.UINT, c.POINTER(w.RECT)]
    assert handle and USER.GetMenuItemRect(None, handle, index, c.byref(bounds))
    USER.SetCursorPos((bounds.left + bounds.right) // 2, (bounds.top + bounds.bottom) // 2)
    USER.mouse_event(2, 0, 0, 0, 0)
    USER.mouse_event(4, 0, 0, 0, 0)


def run(exe, root):
    profile = root / "profile"
    profile.mkdir()
    (profile / "settings.json").write_text(json.dumps({
        "interfaceLanguage": "en-US", "enableDht": 0, "downloadFolder": str(root), "showAddDialog": False,
    }), encoding="utf8")
    filename = "ot-file-command-fixture.cmd"
    payload = b"@echo off\r\necho opened > \"%~dp0opened.txt\"\r\n"
    (root / filename).write_bytes(payload)
    source = root / "file.torrent"
    source.write_bytes(encode({b"info": {
        b"name": filename.encode(), b"length": len(payload), b"piece length": 16384,
        b"pieces": sha1(payload).digest(), b"private": 1,
    }}))
    process = subprocess.Popen([exe, source], cwd=root, env=dict(os.environ, OT_PROFILE_DIR=str(profile)))
    details = None
    try:
        pid = process.pid
        window = popup(pid, "en-US", "FormMain")
        form = "FormMain"
        status = child(window, form, "StatusBarMain")
        version = c.create_unicode_buffer(32)
        remote_message(pid, status, 0x040d, 3, version, read=True)
        assert version.value == "v" + exe.parent.parent.name.removeprefix("staging-"), version.value
        jobs = child(window, form, "ListViewTorrents")
        wait_for(lambda: state_image(pid, jobs, 4) == 13, "Fixture did not finish checking", 25)
        remote_message(pid, jobs, 0x102b, 0, ListItem(0, 0, 0, 2, 2))
        tap(child(window, form, "PageControlDetails"), 0x27)
        files = child(window, form, "ListViewFiles")
        wait_for(lambda: USER.SendMessageW(files, 0x1004, 0, 0) == 1, "File row missing")
        remote_message(pid, files, 0x102b, 0, ListItem(0, 0, 0, 2, 2))
        menu(window, files, 0)
        details = wait_for(lambda: next((w for w in windows() if USER.IsWindowVisible(w)
                                          and filename in caption(w) and window_class(w) == "#32770"), None),
                           "Windows file properties window did not open", 10)
        close(details)
        details = None
        menu(window, files, 1)
        wait_for((root / "opened.txt").is_file, "Windows did not launch the fixture", 10)
        menu(window, files, 2)
        explorer = wait_for(lambda: next((handle for handle in windows()
                            if window_class(handle) == "CabinetWClass" and root.name in caption(handle)), None),
                            "Explorer did not show the containing folder", 15)
        close(explorer)
        USER.PostMessageW(window, 0x0113, 2, 0)
        close(window)
        assert process.wait(timeout=15) in (0, 1)
    finally:
        if details:
            USER.PostMessageW(details, 0x0010, 0, 0)
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ot-file-actions-") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
    print("File properties, open, containing folder and status-bar version passed.")
