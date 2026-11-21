// +------------------------------------------------------------+
// | EN  Handles main-window commands and transfer updates.     |
// | UK  Обробляє команди головного вікна й оновлює стан задач. |
// +------------------------------------------------------------+
#include "MainWindow.h"
#include "ReferenceDialog.h"
#include "../commands/OpenTorrent.h"
#include "../engine/TorrentSource.h"
#include <exception>
#include <iterator>
#include <string>

namespace {
std::wstring Rate(std::int64_t bytesPerSecond)
{
    return std::to_wstring(bytesPerSecond / 1024) + L" KiB/с";
}
}

void MainWindow::OpenFileDialog()
{
    try {
        const auto path = OpenTorrent(m_hWnd);
        if (!path) return;
        const TorrentSource source(*path);
        const auto destination = ChooseTorrentDestination(m_hWnd, dark_, source.Name(), source.Size());
        if (!destination) return;
        const int task = transfers_.Add(source, destination->folder, destination->start);
        UpdateTransfers();
        const auto list = layout_.Find(L"ListViewTorrents");
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
        ListView_SetItemState(list, task, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, task, FALSE);
    } catch (const std::exception&) {
        MessageBox(L"Не вдалося додати торрент. Перевірте файл, папку та список задач.",
            L"Only Torrent", MB_OK | MB_ICONERROR);
    }
}

void MainWindow::UpdateTransfers()
{
    snapshots_ = transfers_.Snapshot();
    const auto& snapshots = snapshots_;
    if (snapshots.empty()) return;
    const HWND list = layout_.Find(L"ListViewTorrents");
    std::int64_t downloadRate = 0, uploadRate = 0;
    for (int row = 0; row < static_cast<int>(snapshots.size()); ++row) {
        const auto& task = snapshots[row];
        if (row == ListView_GetItemCount(list)) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.pszText = const_cast<wchar_t*>(L"");
            if (ListView_InsertItem(list, &item) < 0) break;
        }
        std::wstring fields[]{L"", task.name, std::to_wstring(task.size),
            std::to_wstring(task.progress / 10000) + L"%", task.state, std::to_wstring(task.seeds),
            std::to_wstring(task.peers), Rate(task.downloadRate), Rate(task.uploadRate),
            std::to_wstring(task.downloaded), std::to_wstring(task.remaining), std::to_wstring(task.uploaded)};
        for (int column = 1; column < static_cast<int>(std::size(fields)); ++column) {
            ListView_SetItemText(list, row, column, fields[column].data());
        }
        downloadRate += task.downloadRate;
        uploadRate += task.uploadRate;
    }
    const HWND status = layout_.Find(L"StatusBarMain");
    const std::wstring labels[]{L"Торрентів: " + std::to_wstring(snapshots.size()),
        L"Вниз: " + Rate(downloadRate), L"Вгору: " + Rate(uploadRate)};
    for (int part = 0; part < 3; ++part)
        SendMessageW(status, SB_SETTEXTW, part, reinterpret_cast<LPARAM>(labels[part].c_str()));
    UpdateTransferDetails();
}

LRESULT MainWindow::DrawTransferList(NMLVCUSTOMDRAW& drawing)
{
    constexpr int progressColumn = 3;
    switch (drawing.nmcd.dwDrawStage) {
    case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        const auto row = drawing.nmcd.dwItemSpec;
        if (drawing.iSubItem != progressColumn || row >= snapshots_.size()) break;
        RECT area{};
        if (!ListView_GetSubItemRect(drawing.nmcd.hdr.hwndFrom, static_cast<int>(row),
                progressColumn, LVIR_BOUNDS, &area)) break;
        TransferProgress::DrawPercentage(drawing.nmcd.hdr.hwndFrom, drawing.nmcd.hdc, area,
            snapshots_[row].progress);
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

void MainWindow::UpdateTransferDetails()
{
    const int row = ListView_GetNextItem(layout_.Find(L"ListViewTorrents"), -1, LVNI_SELECTED);
    UpdateTrackers(row);
    const auto headline = layout_.Find(L"LabelProgress");
    const auto legend = layout_.Find(L"LabelBlockLegend");
    const auto info = layout_.Find(L"MemoInfo");
    if (row < 0 || static_cast<std::size_t>(row) >= snapshots_.size()) {
        progress_.SetPieces({}, dark_);
        ::SetWindowTextW(headline, L"Не вибрано торрент");
        ::SetWindowTextW(legend, L"");
        ::SetWindowTextW(info, L"Виберіть торрент, щоб переглянути відомості.");
        return;
    }
    const auto& task = snapshots_[row];
    auto pieces = transfers_.Pieces(row);
    const auto title = task.state + L" · " + std::to_wstring(task.progress / 10000) + L"%";
    const auto key = pieces.empty() ? std::wstring{} : L"Частин: " + std::to_wstring(pieces.size()) +
        L" · синій — перевірено; сірий — ще не перевірено";
    const auto details = task.name + L"\r\nЗавантажено: " + std::to_wstring(task.downloaded) +
        L" / " + std::to_wstring(task.size) + L" байт";
    progress_.SetPieces(std::move(pieces), dark_);
    ::SetWindowTextW(headline, title.c_str());
    ::SetWindowTextW(legend, key.c_str());
    ::SetWindowTextW(info, details.c_str());
}

void MainWindow::UpdateTransferCommands()
{
    const bool selected = ListView_GetSelectedCount(layout_.Find(L"ListViewTorrents")) != 0;
    const auto& form = layout_.Definition();
    for (int index = 0; index < static_cast<int>(form.count); ++index) {
        const auto name = form.nodes[index].name;
        const int command = FormLayout::FirstControl + index;
        if (name == L"ToolButtonStart" || name == L"ToolButtonPause")
            SendMessageW(layout_.Find(L"ToolBarMain"), TB_ENABLEBUTTON, command, MAKELPARAM(selected, 0));
        if (name == L"MenuItemStart" || name == L"MenuItemPause")
            EnableMenuItem(contextMenu_, command, MF_BYCOMMAND | (selected ? MF_ENABLED : MF_GRAYED));
    }
}

void MainWindow::SetSelectedRunning(bool running)
{
    try {
        const auto list = layout_.Find(L"ListViewTorrents");
        int row = -1;
        while ((row = ListView_GetNextItem(list, row, LVNI_SELECTED)) >= 0)
            transfers_.SetRunning(row, running);
        UpdateTransfers();
    } catch (const std::exception&) {
        MessageBox(L"Не вдалося змінити стан торрента.", L"Only Torrent", MB_OK | MB_ICONERROR);
    }
}

LRESULT MainWindow::OnCommand(UINT, WPARAM wParam, LPARAM, BOOL& handled)
{
    const int id = LOWORD(wParam);
    const auto* node = layout_.Command(id);
    if (!node) { handled = FALSE; return 0; }
    const auto name = node->name;
    if (name == L"MenuItemAdd" || name == L"ToolButtonAdd") OpenFileDialog();
    else if (name == L"MenuItemStart" || name == L"ToolButtonStart") SetSelectedRunning(true);
    else if (name == L"MenuItemPause" || name == L"ToolButtonPause") SetSelectedRunning(false);
    else if (name == L"MenuItemAddLink") ShowReferenceDialog(m_hWnd, ReferenceWindow::AddLink, dark_);
    else if (name == L"MenuItemImport") ShowReferenceDialog(m_hWnd, ReferenceWindow::ImportTasks, dark_);
    else if (name == L"MenuItemPreferences" || name == L"ToolButtonPreferences")
        ShowReferenceDialog(m_hWnd, ReferenceWindow::Preferences, dark_);
    else if (name == L"MenuItemAbout") ShowReferenceDialog(m_hWnd, ReferenceWindow::About, dark_);
    else if (name == L"MenuItemUpdate") ShowReferenceDialog(m_hWnd, ReferenceWindow::Updater, dark_);
    else if (name == L"MenuItemExit") PostMessage(WM_CLOSE);
    else if (name == L"MenuItemTheme" || name == L"ToolButtonTheme") {
        dark_ = !dark_;
        layout_.SetDark(dark_);
        UpdateTransferDetails();
        const auto& form = layout_.Definition();
        for (int i = 0; i < static_cast<int>(form.count); ++i) {
            if (form.nodes[i].name == L"MenuItemTheme")
                CheckMenuItem(GetMenu(), FormLayout::FirstControl + i, dark_ ? MF_CHECKED : MF_UNCHECKED);
            if (form.nodes[i].name == L"ToolButtonTheme")
                SendMessageW(layout_.Find(L"ToolBarMain"), TB_CHECKBUTTON,
                    FormLayout::FirstControl + i, MAKELPARAM(dark_, 0));
        }
    } else {
        const HWND panel = name == L"MenuItemToolbar" ? layout_.Find(L"ToolBarMain") :
            name == L"MenuItemSidebar" ? layout_.Find(L"TreeViewSidebar") :
            name == L"MenuItemDetails" ? layout_.Find(L"PageControlDetails") : nullptr;
        if (panel) {
            const bool show = (::GetWindowLongPtrW(panel, GWL_STYLE) & WS_VISIBLE) == 0;
            ::ShowWindow(panel, show ? SW_SHOW : SW_HIDE);
            CheckMenuItem(GetMenu(), id, show ? MF_CHECKED : MF_UNCHECKED);
            layout_.Arrange();
        }
    }
    return 0;
}

LRESULT MainWindow::OnTimer(UINT, WPARAM timer, LPARAM, BOOL& handled)
{
    handled = timer == transferTimer;
    if (handled) {
        try {
            UpdateTransfers();
        } catch (const std::exception&) {
            SendMessageW(layout_.Find(L"StatusBarMain"), SB_SETTEXTW, 0,
                reinterpret_cast<LPARAM>(L"Не вдалося оновити стан задач"));
        }
    }
    return 0;
}
