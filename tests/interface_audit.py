# +-------------------------------------------------------------------------+
# | EN  Drives native controls in an isolated Only Torrent instance.       |
# | UK  Перевіряє нативні контроли в ізольованому екземплярі Only Torrent.  |
# +-------------------------------------------------------------------------+
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import uuid

from task_restore import create


ROOT = Path(__file__).resolve().parents[1]
USER = c.WinDLL("user32", use_last_error=True)
KERNEL = c.WinDLL("kernel32", use_last_error=True)
USER.SetProcessDpiAwarenessContext.argtypes = [w.HANDLE]
USER.SetProcessDpiAwarenessContext(c.c_void_p(-4))
CALLBACK = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
USER.EnumWindows.argtypes = [CALLBACK, w.LPARAM]
USER.EnumChildWindows.argtypes = [w.HWND, CALLBACK, w.LPARAM]
USER.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
USER.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
USER.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
USER.GetDlgCtrlID.argtypes = [w.HWND]
USER.IsWindowVisible.argtypes = [w.HWND]
USER.IsWindowEnabled.argtypes = [w.HWND]
USER.ClientToScreen.argtypes = [w.HWND, c.POINTER(w.POINT)]
USER.GetCursorPos.argtypes = [c.POINTER(w.POINT)]
USER.SetCursorPos.argtypes = [c.c_int, c.c_int]
USER.SetForegroundWindow.argtypes = [w.HWND]
USER.GetForegroundWindow.restype = w.HWND
USER.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
USER.WindowFromPoint.argtypes = [w.POINT]
USER.WindowFromPoint.restype = w.HWND
USER.GetDpiForWindow.argtypes = [w.HWND]
USER.mouse_event.argtypes = [w.DWORD, w.DWORD, w.DWORD, w.DWORD, w.WPARAM]
USER.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
USER.SendMessageW.restype = w.LPARAM
USER.PostMessageW.argtypes = USER.SendMessageW.argtypes
KERNEL.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
KERNEL.OpenProcess.restype = w.HANDLE
KERNEL.VirtualAllocEx.argtypes = [w.HANDLE, c.c_void_p, c.c_size_t, w.DWORD, w.DWORD]
KERNEL.VirtualAllocEx.restype = c.c_void_p
KERNEL.VirtualFreeEx.argtypes = [w.HANDLE, c.c_void_p, c.c_size_t, w.DWORD]
KERNEL.ReadProcessMemory.argtypes = [w.HANDLE, c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p]
KERNEL.WriteProcessMemory.argtypes = KERNEL.ReadProcessMemory.argtypes
KERNEL.CloseHandle.argtypes = [w.HANDLE]
CATALOGS = {locale: json.loads((ROOT / "Languages" / f"{locale}.json").read_text(encoding="utf-8"))
            for locale in ("uk-UA", "en-US")}
SOURCE = (ROOT / "src/ui/ReferenceForms.inc").read_text(encoding="utf-8")
FORMS = {form: re.findall(r'Kind::(\w+), -?\d+, L"([^"]+)"', body)
         for form, body in re.findall(r"constexpr Node (Form\w+)Nodes\[\] = \{(.*?)\n\};", SOURCE, re.S)}
NONWINDOWS = {"MainMenu", "PopupMenu", "MenuItem", "ToolButton"}
REPORT = []


class ListItem(c.Structure):
    _fields_ = [("mask", w.UINT), ("index", c.c_int), ("subitem", c.c_int),
                ("state", w.UINT), ("state_mask", w.UINT)]


def control_id(form, name):
    return 1000 + next(index for index, (_, key) in enumerate(FORMS[form]) if key == name)


def windows(parent=None):
    result = []

    @CALLBACK
    def record(window, _):
        result.append(window)
        return True

    if parent is None:
        USER.EnumWindows(record, 0)
    else:
        USER.EnumChildWindows(parent, record, 0)
    return result


def window_class(window):
    text = c.create_unicode_buffer(150)
    USER.GetClassNameW(window, text, len(text))
    return text.value


def caption(window):
    text = c.create_unicode_buffer(1024)
    USER.GetWindowTextW(window, text, len(text))
    return text.value


def owned(pid):
    result = []
    for window in windows():
        owner = w.DWORD()
        USER.GetWindowThreadProcessId(window, c.byref(owner))
        if owner.value == pid and USER.IsWindowVisible(window):
            result.append(window)
    return result


def wait_for(check, description, seconds=5):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        value = check()
        if value:
            return value
        time.sleep(.05)
    raise AssertionError(description)


def child(window, form, name):
    expected = control_id(form, name)
    return next(handle for handle in windows(window) if USER.GetDlgCtrlID(handle) == expected)


def command(window, form, name):
    USER.PostMessageW(window, 0x111, control_id(form, name), 0)


def tap(window, key):
    USER.SendMessageW(window, 0x100, key, 0)
    USER.SendMessageW(window, 0x101, key, 0)


def set_text(window, value):
    text = c.create_unicode_buffer(value)
    USER.SendMessageW(window, 0x000c, 0, c.addressof(text))


def remote_message(pid, window, message, argument, data, read=False):
    process = KERNEL.OpenProcess(0x38, False, pid)
    if not process:
        raise c.WinError(c.get_last_error())
    address = None
    try:
        address = KERNEL.VirtualAllocEx(process, None, c.sizeof(data), 0x3000, 4)
        if not address or not KERNEL.WriteProcessMemory(process, address, c.byref(data), c.sizeof(data), None):
            raise c.WinError(c.get_last_error())
        result = USER.SendMessageW(window, message, argument, address)
        if read and not KERNEL.ReadProcessMemory(process, address, c.byref(data), c.sizeof(data), None):
            raise c.WinError(c.get_last_error())
        return result
    finally:
        if address:
            KERNEL.VirtualFreeEx(process, address, 0, 0x8000)
        KERNEL.CloseHandle(process)


def size_columns(pid, window, form, name, columns):
    listview = child(window, form, name)
    for index in columns:
        column = (c.c_int * 16)(1)  # LVCF_FMT
        assert remote_message(pid, listview, 0x105f, index, column, read=True), (name, index)
        assert column[1] & 3 == 1, (name, index, column[1])


def toolbar_click(pid, window, name):
    toolbar = child(window, "FormMain", "ToolBarMain")
    rect = w.RECT()
    if not remote_message(pid, toolbar, 0x433, control_id("FormMain", name), rect, read=True):
        raise AssertionError("Toolbar command rectangle unavailable")
    identifier = control_id("FormMain", name)
    if not USER.SendMessageW(toolbar, 0x409, identifier, 0):
        raise AssertionError(f"Toolbar button {name} is disabled")
    screen = w.POINT((rect.left + rect.right) // 2, (rect.top + rect.bottom) // 2)
    hit = remote_message(pid, toolbar, 0x445, 0, screen)
    if hit != USER.SendMessageW(toolbar, 0x419, identifier, 0):
        raise AssertionError(f"{name} not at the reported toolbar coordinates")
    USER.ClientToScreen(toolbar, c.byref(screen))
    old = w.POINT()
    USER.GetCursorPos(c.byref(old))
    USER.SetWindowPos(window, -1, 0, 0, 0, 0, 3)
    try:
        USER.SetForegroundWindow(window)
        wait_for(lambda: USER.GetForegroundWindow() == window, "Could not activate the test window")
        wait_for(lambda: USER.WindowFromPoint(screen) == toolbar, "Toolbar covered by another window")
        if not USER.SetCursorPos(screen.x, screen.y):
            raise c.WinError(c.get_last_error())
        time.sleep(.12)
        USER.mouse_event(2, 0, 0, 0, 0)
        time.sleep(.08)
        USER.mouse_event(4, 0, 0, 0, 0)
        time.sleep(.15)
    finally:
        USER.SetCursorPos(old.x, old.y)
        USER.SetWindowPos(window, -2, 0, 0, 0, 0, 3)


def inspect(window, form):
    actual = {USER.GetDlgCtrlID(handle) for handle in windows(window)}
    missing = [name for index, (kind, name) in enumerate(FORMS[form])
               if kind not in NONWINDOWS and 1000 + index not in actual]
    if missing:
        raise AssertionError(f"{form} missing controls: {missing}")
    return sum(kind not in NONWINDOWS for kind, _ in FORMS[form])


def popup(pid, locale, form):
    title = CATALOGS[locale][f"form.{form}.title"]
    return wait_for(lambda: next((handle for handle in owned(pid) if caption(handle) == title), None), title)


def close(window):
    USER.PostMessageW(window, 0x0010, 0, 0)
    if window_class(window) == "OnlyTorrentCppMain":
        prompt = exit_prompt(window)
        USER.PostMessageW(prompt, 0x111, 6, 0)  # IDYES
    wait_for(lambda: not USER.IsWindowVisible(window), "Window did not close")


def exit_prompt(window):
    pid = w.DWORD()
    USER.GetWindowThreadProcessId(window, c.byref(pid))
    titles = {catalog["ui.exit.title"] for catalog in CATALOGS.values()}
    return wait_for(lambda: next((handle for handle in owned(pid.value) if caption(handle) in titles), None),
                    "Exit confirmation did not appear")


def record(name, action):
    try:
        REPORT.append({"case": name, "result": "pass", "detail": action()})
    except Exception as error:
        REPORT.append({"case": name, "result": "fail", "detail": str(error)})


def dialog(pid, main, locale, form, name):
    command(main, "FormMain", name)
    window = popup(pid, locale, form)
    try:
        return inspect(window, form)
    finally:
        close(window)


def theme(pid, hwnd):
    tree = child(hwnd, "FormMain", "TreeViewSidebar")
    light = USER.SendMessageW(tree, 0x111f, 0, 0)
    toolbar_click(pid, hwnd, "ToolButtonTheme")
    wait_for(lambda: USER.SendMessageW(tree, 0x111f, 0, 0) != light, "Dark palette not applied")
    time.sleep(USER.GetDoubleClickTime() / 1000)
    toolbar_click(pid, hwnd, "ToolButtonTheme")
    wait_for(lambda: USER.SendMessageW(tree, 0x111f, 0, 0) == light, "Light palette not restored")
    return {"light": light, "dpi": USER.GetDpiForWindow(hwnd)}


def menu_theme(hwnd):
    tree = child(hwnd, "FormMain", "TreeViewSidebar")
    light = USER.SendMessageW(tree, 0x111f, 0, 0)
    command(hwnd, "FormMain", "MenuItemTheme")
    wait_for(lambda: USER.SendMessageW(tree, 0x111f, 0, 0) != light, "Dark palette not applied from menu")
    command(hwnd, "FormMain", "MenuItemTheme")
    wait_for(lambda: USER.SendMessageW(tree, 0x111f, 0, 0) == light, "Light palette not restored from menu")
    return True


def tabs(hwnd, form, control, count):
    tab = child(hwnd, form, control)
    for number in range(1, count):
        tap(tab, 0x27)
        wait_for(lambda: USER.SendMessageW(tab, 0x130b, 0, 0) == number, f"{form} tab {number}")
    return count


def preferences(pid, hwnd, locale):
    command(hwnd, "FormMain", "MenuItemPreferences")
    window = popup(pid, locale, "FormPreferences")
    try:
        controls = inspect(window, "FormPreferences")
        tree = child(window, "FormPreferences", "TreeViewCategories")
        tab = child(window, "FormPreferences", "PageControlSettings")
        for page in range(1, 6):
            tap(tree, 0x28)
            wait_for(lambda: USER.SendMessageW(tab, 0x130b, 0, 0) == page,
                     f"Preference page {page} not selected")
        for _ in range(5):
            tap(tree, 0x26)
        language = child(window, "FormPreferences", "ComboBoxLanguage")
        expected = 1 if locale == "en-US" else 0
        if USER.SendMessageW(language, 0x147, 0, 0) != expected:
            raise AssertionError("Wrong initial language")
        return controls
    finally:
        close(window)


def transfer(pid, hwnd, locale, run):
    fixture = run / "audit.torrent"
    create(fixture)
    target = run / "data"
    target.mkdir()
    command(hwnd, "FormMain", "MenuItemAdd")
    picker = wait_for(lambda: next((win for win in owned(pid)
        if caption(win) == CATALOGS[locale]["ui.open.title"]), None),
                      "Torrent picker")
    try:
        edits = wait_for(lambda: [win for win in windows(picker)
            if window_class(win) == "Edit" and USER.IsWindowVisible(win)], "File name field not found")
        set_text(edits[-1], str(fixture))
        USER.PostMessageW(picker, 0x111, 1, 0)
        window = popup(pid, locale, "FormAddTorrent")
    except Exception:
        if USER.IsWindowVisible(picker):
            close(picker)
        raise
    try:
        controls = inspect(window, "FormAddTorrent")
        size_columns(pid, window, "FormAddTorrent", "ListViewFiles", [1])
        size_columns(pid, window, "FormAddTorrent", "ListViewOrder", [2])
        tabs(window, "FormAddTorrent", "PageControlTask", 4)
        overview = child(window, "FormAddTorrent", "PageControlTask")
        for _ in range(3):
            tap(overview, 0x25)
        files = child(window, "FormAddTorrent", "ListViewFiles")
        if USER.SendMessageW(files, 0x1004, 0, 0) != 2:
            raise AssertionError("Two files expected")
        search = child(window, "FormAddTorrent", "EditSearch")
        set_text(search, "A.BIN")
        wait_for(lambda: USER.SendMessageW(files, 0x1004, 0, 0) == 1, "Search did not filter files")
        set_text(search, "")
        wait_for(lambda: USER.SendMessageW(files, 0x1004, 0, 0) == 2, "Clearing search did not show all files")
        other = child(window, "FormAddTorrent", "CheckBoxOther")
        USER.SendMessageW(other, 0xf5, 0, 0)
        if USER.SendMessageW(files, 0x102c, 0, 0xf000) != 0x1000:
            raise AssertionError("File-type control did not clear its group")
        USER.SendMessageW(other, 0xf5, 0, 0)
        box = child(window, "FormAddTorrent", "CheckBoxAll")
        USER.SendMessageW(box, 0xf5, 0, 0)
        state = USER.SendMessageW(files, 0x102c, 0, 0xf000)
        if state != 0x1000:
            raise AssertionError("Select all did not clear file checkboxes")
        USER.SendMessageW(box, 0xf5, 0, 0)
        remote_message(pid, files, 0x102b, 1, ListItem(0, 1, 0, 0x1000, 0xf000))
        set_text(child(window, "FormAddTorrent", "ComboBoxFolder"), str(target))
        command(window, "FormAddTorrent", "ButtonDownloadLater")
        wait_for(lambda: not USER.IsWindowVisible(window), "Add later dialog did not close")
    finally:
        if USER.IsWindowVisible(window):
            close(window)
    tasks = child(hwnd, "FormMain", "ListViewTorrents")
    wait_for(lambda: USER.SendMessageW(tasks, 0x1004, 0, 0) == 1, "Task not listed")
    saved = json.loads((run / "profile/Tasks/1.json").read_text(encoding="utf-8"))
    if saved["running"] or saved["filePriorities"] != [4, 0]:
        raise AssertionError(f"Unexpected paused file choices: {saved}")
    def task_commands(click):
        click("ToolButtonStart")
        wait_for(lambda: json.loads((run / "profile/Tasks/1.json").read_text(encoding="utf-8"))["running"], "Start not saved")
        click("ToolButtonPause")
        wait_for(lambda: not json.loads((run / "profile/Tasks/1.json").read_text(encoding="utf-8"))["running"], "Pause not saved")

    record(locale + " task toolbar mouse", lambda: task_commands(lambda name: toolbar_click(pid, hwnd, name)))
    record(locale + " task command routing", lambda: task_commands(lambda name: command(hwnd, "FormMain", name)))
    tree = child(hwnd, "FormMain", "TreeViewSidebar")
    tap(tree, 0x28)
    wait_for(lambda: USER.SendMessageW(tasks, 0x1004, 0, 0) == 0, "Downloading filter showed paused task")
    tap(tree, 0x26)
    wait_for(lambda: USER.SendMessageW(tasks, 0x1004, 0, 0) == 1, "All tasks filter did not restore task")
    return controls


def checks(executable, run, locale):
    profile = run / "profile"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({"schemaVersion": 1, "interfaceLanguage": locale}))
    env = dict(os.environ, OT_PROFILE_DIR=str(profile))
    process = subprocess.Popen([executable], env=env)
    try:
        hwnd = popup(process.pid, locale, "FormMain")
        record(locale + " main controls", lambda: inspect(hwnd, "FormMain"))
        record(locale + " torrent size columns",
               lambda: size_columns(process.pid, hwnd, "FormMain", "ListViewTorrents", [2, 9, 10, 11]))
        record(locale + " file size column",
               lambda: size_columns(process.pid, hwnd, "FormMain", "ListViewFiles", [1]))
        record(locale + " menu theme", lambda: menu_theme(hwnd))
        record(locale + " toolbar theme", lambda: theme(process.pid, hwnd))
        for name, control in (("MenuItemToolbar", "ToolBarMain"), ("MenuItemSidebar", "TreeViewSidebar"),
                              ("MenuItemDetails", "PageControlDetails")):
            record(locale + " " + name, lambda: panel_toggle(hwnd, name, control))
        record(locale + " detail tabs", lambda: tabs(hwnd, "FormMain", "PageControlDetails", 6))
        record(locale + " preferences pages and language selector", lambda: preferences(process.pid, hwnd, locale))
        for form, menu in (("FormAddLink", "MenuItemAddLink"), ("FormImportTasks", "MenuItemImport"),
                           ("FormAbout", "MenuItemAbout")):
            record(locale + " " + form, lambda: dialog(process.pid, hwnd, locale, form, menu))
        if locale == "uk-UA":
            record(locale + " add and task commands", lambda: transfer(process.pid, hwnd, locale, run))
        close(hwnd)
        process.wait(timeout=10)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
    record(locale + " language persistence", lambda: language_persistence(executable, env, locale, profile))
    (profile / "settings.json").write_text(json.dumps({"schemaVersion": 1, "interfaceLanguage": locale}))
    process = subprocess.Popen([executable, "--preview-uninstall"], env=env)
    try:
        window = popup(process.pid, locale, "FormUninstall")
        record(locale + " FormUninstall", lambda: inspect(window, "FormUninstall"))
        close(window)
        process.wait(timeout=5)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


def panel_toggle(hwnd, name, control):
    window = child(hwnd, "FormMain", control)
    for visible in (False, True):
        command(hwnd, "FormMain", name)
        wait_for(lambda: bool(USER.IsWindowVisible(window)) == visible, name)
    return True


def language_persistence(executable, env, locale, profile):
    profile = profile.with_name("language-profile")
    profile.mkdir()
    (profile / "settings.json").write_text(json.dumps({"schemaVersion": 1, "interfaceLanguage": locale}))
    env = dict(env, OT_PROFILE_DIR=str(profile))
    process = subprocess.Popen([executable], env=env)
    try:
        main = popup(process.pid, locale, "FormMain")
        command(main, "FormMain", "MenuItemPreferences")
        window = popup(process.pid, locale, "FormPreferences")
        language = child(window, "FormPreferences", "ComboBoxLanguage")
        target = "uk-UA" if locale == "en-US" else "en-US"
        USER.SendMessageW(language, 0x14e, int(target == "en-US"), 0)
        command(window, "FormPreferences", "ButtonApply")
        wait_for(lambda: json.loads((profile / "settings.json").read_text(encoding="utf-8"))
            .get("interfaceLanguage") == target, "Language choice was not persisted")
        return target
    finally:
        # Apply shows a native modal notice. This fixture has no tasks to flush.
        if process.poll() is None:
            process.kill()
            process.wait()


def main():
    executable = (ROOT / "out/Release/otorrent.exe").resolve()
    run = ROOT / "build" / ("ui-audit-" + uuid.uuid4().hex[:8])
    for locale in CATALOGS:
        record(locale + " process", lambda: checks(executable, run / locale, locale))
    log = run / "report.json"
    log.write_text(json.dumps(REPORT, ensure_ascii=False, indent=2), encoding="utf-8")
    print(log)
    for case in REPORT:
        print(f"{case['result']}: {case['case']} - {case['detail']}")
    return int(any(case["result"] == "fail" for case in REPORT))


if __name__ == "__main__":
    sys.exit(main())
