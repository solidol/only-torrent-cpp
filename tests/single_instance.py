# +-------------------------------------------------------------+
# | EN  Exercises relaunch, startup races and tray activation.  |
# | UK  Перевіряє повторний запуск, одночасний старт і трей.      |
# +-------------------------------------------------------------+
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from interface_audit import USER, close, command, owned, popup, wait_for, window_class


def run(exe, profile):
    env = dict(os.environ, OT_PROFILE_DIR=str(profile))
    processes = []

    def launch():
        process = subprocess.Popen([exe], env=env, cwd=profile)
        processes.append(process)
        return process

    def relaunch(owner, expected_window):
        duplicate = launch()
        assert duplicate.wait(timeout=12) == 0
        assert owner.poll() is None
        wait_for(lambda: USER.GetForegroundWindow() == expected_window, "Existing window did not gain focus")

    try:
        first, second = launch(), launch()
        wait_for(lambda: (first.poll() is None) != (second.poll() is None), "Both startup processes stayed alive", 12)
        owner, duplicate = (first, second) if first.poll() is None else (second, first)
        assert duplicate.returncode == 0
        window = popup(owner.pid, "uk-UA", "FormMain")
        assert sum(window_class(handle) == "OnlyTorrentCppMain" for handle in owned(owner.pid)) == 1
        relaunch(owner, window)

        USER.PostMessageW(window, 0x112, 0xf020, 0)
        wait_for(lambda: not USER.IsWindowVisible(window), "Client did not minimize to tray")
        relaunch(owner, window)
        assert USER.IsWindowVisible(window)

        command(window, "FormMain", "MenuItemPreferences")
        preferences = popup(owner.pid, "uk-UA", "FormPreferences")
        relaunch(owner, preferences)
        close(preferences)
        close(window)
        assert owner.wait(timeout=12) in (0, 1)

        restarted = launch()
        close(popup(restarted.pid, "uk-UA", "FormMain"))
        assert restarted.wait(timeout=12) in (0, 1)
    finally:
        for process in processes:
            if process.poll() is None:
                process.kill()
                process.wait()


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="otorrent-instance-") as folder:
        run(executable, Path(folder))
    print("Concurrent startup, plain relaunch, tray restore, modal focus and clean restart passed.")
