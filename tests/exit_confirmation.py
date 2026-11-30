# +-------------------------------------------------------------+
# | EN  Tests exit confirmation and updater shutdown on Windows. |
# | UK  Перевіряє запит виходу й закриття клієнта апдейтером.     |
# +-------------------------------------------------------------+
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from interface_audit import USER, exit_prompt, popup, wait_for


def run(executable, profile):
    env = dict(os.environ, OT_PROFILE_DIR=str(profile))
    process = subprocess.Popen([executable], env=env, cwd=profile)
    try:
        window = popup(process.pid, "uk-UA", "FormMain")
        USER.PostMessageW(window, 0x0010, 0, 0)
        prompt = exit_prompt(window)
        USER.PostMessageW(prompt, 0x111, 7, 0)  # IDNO
        wait_for(lambda: not USER.IsWindowVisible(prompt), "Cancel did not dismiss prompt")
        assert USER.IsWindowVisible(window) and process.poll() is None

        USER.SetForegroundWindow(window)
        wait_for(lambda: USER.GetForegroundWindow() == window, "Client did not gain focus")
        for key, flags in [(0x12, 0), (0x73, 0), (0x73, 2), (0x12, 2)]:
            USER.keybd_event(key, 0, flags, 0)
        USER.PostMessageW(exit_prompt(window), 0x111, 6, 0)  # IDYES
        assert process.wait(timeout=15) in (0, 1)

        process = subprocess.Popen([executable], env=env, cwd=profile)
        window = popup(process.pid, "uk-UA", "FormMain")
        USER.PostMessageW(window, 0x0010, 0x4F545550, 0)
        assert process.wait(timeout=15) in (0, 1)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="otorrent-exit-") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
    print("Close cancellation, Alt+F4 confirmation and updater shutdown passed.")
