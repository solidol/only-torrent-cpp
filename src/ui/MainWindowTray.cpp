// +-----------------------------------------------------+
// | EN  Handles the Windows notification area icon.     |
// | UK  Керує значком в області сповіщень Windows.      |
// +-----------------------------------------------------+
#include "MainWindow.h"
#include "Localization.h"
#include <shellapi.h>

void MainWindow::SetTray(bool visible)
{
    if (trayVisible_ == visible) return;
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = m_hWnd;
    data.uID = 1;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = WM_APP + 20;
    data.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(100));
    if (!data.hIcon) data.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy_s(data.szTip, Tr(L"form.FormMain.title"), _TRUNCATE);
    if (visible) trayVisible_ = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    else {
        Shell_NotifyIconW(NIM_DELETE, &data);
        trayVisible_ = false;
    }
}

void MainWindow::ActivateInstance()
{
    SetTray(false);
    if (IsIconic() || !IsWindowVisible()) ShowWindow(SW_RESTORE);
    const HWND popup = ::GetLastActivePopup(m_hWnd);
    ::SetForegroundWindow(!::IsWindowEnabled(m_hWnd) && ::IsWindowVisible(popup) ? popup : m_hWnd);
}

LRESULT MainWindow::OnTray(UINT, WPARAM, LPARAM event, BOOL&)
{
    if (event == WM_LBUTTONUP || event == WM_LBUTTONDBLCLK || event == WM_RBUTTONUP) {
        ActivateInstance();
    }
    return 0;
}

LRESULT MainWindow::OnDestroyTray(UINT, WPARAM, LPARAM, BOOL& handled)
{
    SetTray(false);
    ::RemovePropW(m_hWnd, L"OnlyTorrentCppProfile");
    handled = FALSE;
    return 0;
}
