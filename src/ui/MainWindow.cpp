// +-------------------------------------------------------------------+
// | EN  Creates the frame, builds menus and handles window events.    |
// | UK  Створює вікно й меню та обробляє події головного вікна.        |
// +-------------------------------------------------------------------+
#include "Localization.h"
#include "MainWindow.h"
#include <string>
#include <stdexcept>
#include <windowsx.h>

MainWindow::~MainWindow()
{
    if (accelerators_) DestroyAcceleratorTable(accelerators_);
    if (contextMenu_) DestroyMenu(contextMenu_);
}

BOOL MainWindow::PreTranslateMessage(MSG* message)
{
    return accelerators_ && TranslateAcceleratorW(m_hWnd, accelerators_, message);
}

void MainWindow::Show(int showCommand)
{
    const auto& form = layout_.Definition();
    const auto size = layout_.Scale({0, 0, form.width, form.height});
    RECT outer{0, 0, size.width, size.height};
    AdjustWindowRectExForDpi(&outer, GetStyle(), TRUE, GetExStyle(), GetDpiForWindow(m_hWnd));
    SetWindowPos(nullptr, 0, 0, outer.right - outer.left, outer.bottom - outer.top,
        SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
    CenterWindow();
    ShowWindow(showCommand);
}

HMENU MainWindow::BuildMenu(int parent, bool popup, std::vector<ACCEL>& accelerators)
{
    HMENU menu = popup ? CreatePopupMenu() : CreateMenu();
    const auto& form = layout_.Definition();
    for (int i = 0; i < static_cast<int>(form.count); ++i) {
        const auto& node = form.nodes[i];
        if (node.parent != parent || node.kind != Kind::MenuItem) continue;
        if (i + 1 < static_cast<int>(form.count) && form.nodes[i + 1].parent == i) {
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(BuildMenu(i, true, accelerators)), Tr(node.text));
            continue;
        }
        if (std::wstring_view(node.text) == L"-") {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            continue;
        }
        const WORD command = static_cast<WORD>(FormLayout::FirstControl + i);
        std::wstring caption(Tr(node.text));
        if (node.shortcut) {
            const WORD key = static_cast<WORD>(node.shortcut & 0xFF);
            BYTE modifiers = FVIRTKEY;
            caption += L'\t';
            if (node.shortcut & 0x4000) { modifiers |= FCONTROL; caption += L"Ctrl+"; }
            if (node.shortcut & 0x2000) { modifiers |= FSHIFT; caption += L"Shift+"; }
            if (node.shortcut & 0x8000) { modifiers |= FALT; caption += L"Alt+"; }
            if (key >= VK_F1 && key <= VK_F24)
                caption += L"F" + std::to_wstring(key - VK_F1 + 1);
            else
                caption += static_cast<wchar_t>(key);
            if (node.flags & 1)
                accelerators.push_back({modifiers, key, command});
        }
        const UINT enabled = (node.flags & 1) && parent != -1 &&
            form.nodes[parent].kind != Kind::PopupMenu ? MF_ENABLED : MF_GRAYED;
        AppendMenuW(menu, MF_STRING | enabled | ((node.flags & 8) ? MF_CHECKED : MF_UNCHECKED),
            command, caption.c_str());
    }
    return menu;
}

LRESULT MainWindow::OnCreate(UINT, WPARAM, LPARAM, BOOL& handled)
{
    std::vector<ACCEL> shortcuts;
    const auto& form = layout_.Definition();
    for (int i = 0; i < static_cast<int>(form.count); ++i) {
        if (form.nodes[i].kind == Kind::MainMenu)
            SetMenu(BuildMenu(i, false, shortcuts));
        if (form.nodes[i].kind == Kind::PopupMenu) {
            contextMenu_ = BuildMenu(i, true, shortcuts);
            AppendMenuW(contextMenu_, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(contextMenu_, MF_STRING, queueUp, Tr(L"ui.queue.up"));
            AppendMenuW(contextMenu_, MF_STRING, queueDown, Tr(L"ui.queue.down"));
        }
    }
    if (!shortcuts.empty())
        accelerators_ = CreateAcceleratorTableW(shortcuts.data(), static_cast<int>(shortcuts.size()));
    SetWindowText(Tr(form.title));
    layout_.Create(m_hWnd);
    SetWindowSubclass(layout_.Find(L"PaintBoxSpeed"), DrawSpeed, 1, reinterpret_cast<DWORD_PTR>(this));
    progress_.Attach(layout_.Find(L"PaintBoxBlocks"));
    LoadAppearance();
    SetTimer(transferTimer, 1000);
    SetTimer(updateTimer, 101 * 60 * 1000);
    updateNotice_ = CreateWindowExW(0, WC_STATICW, L"", WS_CHILD | SS_RIGHT | SS_CENTERIMAGE,
        0, 0, 0, 0, m_hWnd, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    CheckForUpdate();
    try {
        const auto profile = ProfileDirectory();
        if (profile.empty()) throw std::runtime_error("Profile unavailable");
        transfers_.SetLimits(LoadTransferLimits());
        const int failures = transfers_.Restore(profile);
        transfers_.SetMetadataDirectory(LoadFolderPreferences().metadataCopies);
        ::SetPropW(m_hWnd, L"OnlyTorrentCppProfile", reinterpret_cast<HANDLE>(ProfileInstanceId()));
        UpdateTransfers();
        if (failures) MessageBox(Tr(L"ui.storage.restoreError"), Tr(form.title), MB_ICONWARNING);
    } catch (const std::exception&) {
        storageUnavailable_ = true;
        MessageBox(Tr(L"ui.storage.unavailable"), Tr(form.title), MB_ICONERROR);
    }
    handled = FALSE;
    return 0;
}

LRESULT MainWindow::OnSize(UINT, WPARAM type, LPARAM, BOOL&)
{
    if (type == SIZE_MINIMIZED) {
        SetTray(true);
        if (trayVisible_) ShowWindow(SW_HIDE);
    } else {
        layout_.Arrange();
        ArrangeUpdateNotice();
    }
    return 0;
}

LRESULT MainWindow::OnNotify(UINT, WPARAM, LPARAM lParam, BOOL& handled)
{
    const auto& notification = *reinterpret_cast<const NMHDR*>(lParam);
    if (notification.hwndFrom == layout_.Find(L"ListViewTorrents")) {
        if (notification.code == NM_DBLCLK) {
            LVHITTESTINFO hit{};
            hit.pt = reinterpret_cast<const NMITEMACTIVATE*>(lParam)->ptAction;
            OpenTaskFolder(TaskAtRow(ListView_SubItemHitTest(notification.hwndFrom, &hit)));
            handled = TRUE;
            return 0;
        }
        if (notification.code == NM_CUSTOMDRAW) {
            handled = TRUE;
            return DrawTransferList(*reinterpret_cast<NMLVCUSTOMDRAW*>(lParam));
        }
        if (notification.code == LVN_COLUMNCLICK) {
            const int column = reinterpret_cast<const NMLISTVIEW*>(lParam)->iSubItem;
            descending_ = column == sortColumn_ && !descending_;
            sortColumn_ = column;
            UpdateTransfers();
        }
        if (!updatingRows_ && notification.code == LVN_ITEMCHANGED) {
            const auto& change = *reinterpret_cast<const NMLISTVIEW*>(lParam);
            if ((change.uOldState ^ change.uNewState) & LVIS_SELECTED) {
                UpdateTransferCommands();
                UpdateTransferDetails();
                UpdateFiles(TaskAtRow(ListView_GetNextItem(notification.hwndFrom, -1, LVNI_SELECTED)));
            }
        }
    }
    if (notification.code == TVN_SELCHANGEDW && notification.hwndFrom == layout_.Find(L"TreeViewSidebar")) {
        category_ = static_cast<int>(reinterpret_cast<const NMTREEVIEWW*>(lParam)->itemNew.lParam);
        UpdateTransfers();
    }
    LRESULT result{};
    handled = layout_.Notify(notification, result);
    if (notification.code == TCN_SELCHANGE && notification.hwndFrom == layout_.Find(L"PageControlDetails")) {
        const int selected = TaskAtRow(ListView_GetNextItem(layout_.Find(L"ListViewTorrents"), -1, LVNI_SELECTED));
        UpdateTrackers(selected);
        UpdatePeers(selected);
        UpdateEventLog(selected);
        UpdateFiles(selected);
    }
    return result;
}

LRESULT MainWindow::OnMinimumSize(UINT, WPARAM, LPARAM lParam, BOOL&)
{
    layout_.MinimumSize(*reinterpret_cast<MINMAXINFO*>(lParam));
    return 0;
}

LRESULT MainWindow::OnDpiChanged(UINT, WPARAM wParam, LPARAM lParam, BOOL&)
{
    layout_.SetDpi(HIWORD(wParam));
    const auto& area = *reinterpret_cast<const RECT*>(lParam);
    SetWindowPos(nullptr, area.left, area.top, area.right - area.left,
        area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
    return 0;
}

LRESULT MainWindow::OnErase(UINT, WPARAM wParam, LPARAM, BOOL&)
{
    RECT bounds{};
    GetClientRect(&bounds);
    const auto dc = reinterpret_cast<HDC>(wParam);
    const HBRUSH brush = layout_.ControlColor(WM_CTLCOLORDLG, dc, nullptr);
    FillRect(dc, &bounds, brush ? brush : GetSysColorBrush(COLOR_BTNFACE));
    return 1;
}

LRESULT MainWindow::OnControlColor(UINT message, WPARAM wParam, LPARAM lParam, BOOL&)
{
    return reinterpret_cast<LRESULT>(layout_.ControlColor(message,
        reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam)));
}

LRESULT MainWindow::OnMeasureMenu(UINT, WPARAM, LPARAM lParam, BOOL& handled)
{
    handled = menuAppearance_.Measure(*reinterpret_cast<MEASUREITEMSTRUCT*>(lParam));
    return handled;
}

LRESULT MainWindow::OnDrawMenu(UINT, WPARAM, LPARAM lParam, BOOL& handled)
{
    handled = menuAppearance_.Draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
    return handled;
}

LRESULT MainWindow::OnPaintChrome(UINT message, WPARAM wParam, LPARAM lParam, BOOL&)
{
    const auto result = DefWindowProc(message, wParam, lParam);
    menuAppearance_.PaintMenuBarGap();
    return result;
}

LRESULT MainWindow::OnMenuChar(UINT, WPARAM wParam, LPARAM lParam, BOOL& handled)
{
    handled = dark_ && !(HIWORD(wParam) & MF_SYSMENU);
    return handled ? menuAppearance_.Mnemonic(LOWORD(wParam), reinterpret_cast<HMENU>(lParam)) : 0;
}

LRESULT MainWindow::OnContextMenu(UINT, WPARAM wParam, LPARAM lParam, BOOL& handled)
{
    const HWND list = layout_.Find(L"ListViewTorrents");
    const HWND origin = reinterpret_cast<HWND>(wParam);
    const HWND files = layout_.Find(L"ListViewFiles");
    if (!origin || (origin != list && origin != files)) { handled = FALSE; return 0; }
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    if (point.x == -1 && point.y == -1) {
        point = {8, 22};
        ::ClientToScreen(origin, &point);
    }
    if (origin == files) {
        ShowFileCommands(point);
        return 0;
    }
    const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    const bool reorder = ListView_GetSelectedCount(list) == 1 && row >= 0 &&
        static_cast<std::size_t>(row) < snapshots_.size() && snapshots_[row].queuePosition >= 0;
    EnableMenuItem(contextMenu_, queueUp, MF_BYCOMMAND | (reorder ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(contextMenu_, queueDown, MF_BYCOMMAND | (reorder ? MF_ENABLED : MF_GRAYED));
    TrackPopupMenu(contextMenu_, TPM_RIGHTBUTTON, point.x, point.y, 0, m_hWnd, nullptr);
    return 0;
}
