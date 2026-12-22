# +------------------------------------------------------------+
# | EN  Checks timestamped events and torrent selection.        |
# | UK  Перевіряє час подій та фільтрування за торентом.         |
# +------------------------------------------------------------+
import ctypes as c
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from interface_audit import USER, ListItem, child, close, command, popup, remote_message, tap, wait_for
from task_restore import create


def run(executable, root):
    profile = root / "profile"
    profile.mkdir()
    (profile / "settings.json").write_text(json.dumps({
        "interfaceLanguage": "en-US", "enableDht": 0,
        "downloadFolder": str(root), "showAddDialog": False
    }), encoding="utf8")
    first, second = root / "first.torrent", root / "second.torrent"
    create(first)
    create(second)
    env = dict(os.environ, OT_PROFILE_DIR=str(profile))
    process = subprocess.Popen([executable, first], cwd=root, env=env)
    try:
        pid = process.pid
        window = popup(pid, "en-US", "FormMain")
        jobs = child(window, "FormMain", "ListViewTorrents")
        assert subprocess.run([executable, second], cwd=root, env=env, timeout=15).returncode == 0
        wait_for(lambda: USER.SendMessageW(jobs, 0x1004, 0, 0) == 2, "Second torrent missing")
        tabs = child(window, "FormMain", "PageControlDetails")
        for _ in range(4):
            tap(tabs, 0x27)
        memo = child(window, "FormMain", "MemoLog")
        assert USER.IsWindowVisible(memo)

        def select(row):
            remote_message(pid, jobs, 0x102b, -1, ListItem(0, 0, 0, 0, 2))
            if row >= 0:
                remote_message(pid, jobs, 0x102b, row, ListItem(0, row, 0, 2, 2))

        def log():
            buffer = c.create_unicode_buffer(4096)
            USER.SendMessageW(memo, 0x000d, len(buffer), c.addressof(buffer))
            return buffer.value

        select(1)
        other = wait_for(log, "Second torrent has no log")
        select(0)
        baseline = wait_for(log, "First torrent has no log")
        command(window, "FormMain", "MenuItemRecheck")
        updated = wait_for(lambda: log() if len(log().splitlines()) > len(baseline.splitlines()) else "",
                           "Recheck did not add an event", 15)
        assert all(re.match(r"^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\s+\S", line)
                   for line in updated.splitlines()), updated
        select(1)
        assert log() == other, log()
        select(-1)
        assert log() == "", log()
        close(window)
        assert process.wait(timeout=15) in (0, 1)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="otorrent-log-") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
    print("Event timestamps, per-torrent recheck isolation and selection clearing passed.")
