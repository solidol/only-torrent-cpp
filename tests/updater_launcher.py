# Verifies that the client launches the separate updater and detects no newer release.
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from interface_audit import ROOT, USER, caption, close, command, popup, wait_for, windows


def control_text(window):
    buffer = c.create_unicode_buffer(1024)
    USER.SendMessageW(window, 0x000D, len(buffer), c.addressof(buffer))
    return buffer.value


def main(source):
    with tempfile.TemporaryDirectory(prefix="ot-launch-update-", dir=ROOT / "build", ignore_cleanup_errors=True) as folder:
        root = Path(folder)
        install = root / "app"
        shutil.copytree(source, install)
        profile = root / "profile"
        profile.mkdir()
        (profile / "settings.json").write_text(json.dumps({"interfaceLanguage": "en-US"}), encoding="utf-8")
        process = subprocess.Popen([install / "otorrent.exe"], env=dict(os.environ, OT_PROFILE_DIR=str(profile)))
        updater = None
        owner = w.DWORD()
        try:
            main_window = popup(process.pid, "en-US", "FormMain")
            baseline = set(windows())
            command(main_window, "FormMain", "MenuItemUpdate")
            updater = wait_for(lambda: next((win for win in windows() if win not in baseline and
                caption(win) == "Only Torrent Update" and USER.IsWindowVisible(win)), None), "Standalone updater window missing", 20)
            USER.GetWindowThreadProcessId(updater, c.byref(owner))
            status = wait_for(lambda: next((control_text(win) for win in windows(updater)
                if any(text in control_text(win) for text in ("up to date", "Update check failed:"))), None),
                "GitHub version check did not finish", 40)
            assert "up to date" in status, status
            assert process.poll() is None
            assert all(not USER.IsWindowEnabled(win) for win in windows(updater) if control_text(win) == "Update")
            print(status)
        finally:
            if updater is not None:
                kernel = c.WinDLL("kernel32", use_last_error=True)
                kernel.OpenProcess.argtypes = (w.DWORD, w.BOOL, w.DWORD)
                kernel.OpenProcess.restype = w.HANDLE
                kernel.WaitForSingleObject.argtypes = (w.HANDLE, w.DWORD)
                kernel.CloseHandle.argtypes = (w.HANDLE,)
                handle = kernel.OpenProcess(0x100000, False, owner.value)
                try:
                    USER.PostMessageW(updater, 0x0010, 0, 0)
                    if handle:
                        result = kernel.WaitForSingleObject(handle, 8000)
                        assert result == 0, f"Updater did not exit (wait={result}, pid={owner.value})"
                finally:
                    if handle:
                        kernel.CloseHandle(handle)
            if process.poll() is None:
                USER.PostMessageW(main_window, 0x0010, 0, 0) if "main_window" in locals() else process.kill()
                process.wait(timeout=15)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
