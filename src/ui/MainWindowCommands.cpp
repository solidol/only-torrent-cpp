// +------------------------------------------------------------+
// | EN  Handles main-window commands and transfer updates.     |
// | UK  Обробляє команди головного вікна й оновлює стан задач. |
// +------------------------------------------------------------+
#include "Localization.h"
#include "../updater/Launch.h"
#include "MainWindow.h"
#include "ReferenceDialog.h"
#include "../commands/OpenTorrent.h"
#include "../engine/TorrentSource.h"
#include <exception>
#include <algorithm>
#include <iterator>
#include <string>

namespace {
std::wstring Rate(std::int64_t bytesPerSecond)
{
    return TrFormat(L"ui.rate", {std::to_wstring(bytesPerSecond / 1024)});
}
}

void MainWindow::OpenFileDialog()
{
    if (storageUnavailable_) {
        MessageBox(Tr(L"ui.storage.unavailable"), Tr(L"form.FormMain.title"), MB_ICONERROR);
        return;
    }
    try {
        const auto path = OpenTorrent(m_hWnd);
        if (!path) return;
        const TorrentSource source(*path);
        const auto destination = ChooseTorrentDestination(m_hWnd, dark_, source.Name(), source.Size(), source.Files());
        if (!destination) return;
        const int task = transfers_.Add(source, destination->folder, destination->start, destination->plan);
        UpdateTransfers();
        const auto list = layout_.Find(L"ListViewTorrents");
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
        for (int row = 0; row < static_cast<int>(snapshots_.size()); ++row) {
            if (snapshots_[row].taskIndex != task) continue;
            ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list, row, FALSE);
            break;
        }
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.transfer.addError"),
            Tr(L"form.FormMain.title"), MB_OK | MB_ICONERROR);
    }
}

void MainWindow::UpdateTransfers()
{
    const HWND list = layout_.Find(L"ListViewTorrents");
    if (!list) return;
    auto tasks = transfers_.Snapshot();
    const auto count = tasks.size();
    std::int64_t downloadRate = 0, uploadRate = 0;
    for (const auto& task : tasks) {
        downloadRate += task.downloadRate;
        uploadRate += task.uploadRate;
    }
    const auto selected = SelectedTasks();
    FilterAndSort(tasks);
    const bool remapped = tasks.size() != snapshots_.size() ||
        !std::equal(tasks.begin(), tasks.end(), snapshots_.begin(), snapshots_.end(),
            [](const auto& left, const auto& right) { return left.taskIndex == right.taskIndex; });
    updatingRows_ = true;
    if (remapped) ListView_DeleteAllItems(list);
    snapshots_ = std::move(tasks);
    const auto& snapshots = snapshots_;
    for (int row = 0; row < static_cast<int>(snapshots.size()); ++row) {
        const auto& task = snapshots[row];
        if (row == ListView_GetItemCount(list)) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.pszText = const_cast<wchar_t*>(L"");
            if (ListView_InsertItem(list, &item) < 0) break;
        }
        const auto queue = task.queuePosition >= 0 ? std::to_wstring(task.queuePosition + 1) : std::wstring{};
        std::wstring fields[]{queue, task.name, FormatSize(task.size),
            std::to_wstring(task.progress / 10000) + L"%", Tr(task.state.c_str()), std::to_wstring(task.seeds),
            std::to_wstring(task.peers), Rate(task.downloadRate), Rate(task.uploadRate),
            FormatSize(task.downloaded), FormatSize(task.remaining), FormatSize(task.uploaded)};
        for (int column = 0; column < static_cast<int>(std::size(fields)); ++column) {
            ListView_SetItemText(list, row, column, fields[column].data());
        }
        if (remapped && std::find(selected.begin(), selected.end(), task.taskIndex) != selected.end())
            ListView_SetItemState(list, row, LVIS_SELECTED, LVIS_SELECTED);
    }
    updatingRows_ = false;
    if (remapped) {
        UpdateTransferCommands();
        UpdateFiles(TaskAtRow(ListView_GetNextItem(list, -1, LVNI_SELECTED)));
    }
    const HWND status = layout_.Find(L"StatusBarMain");
    const std::wstring labels[]{transfers_.StorageProblem() ? Tr(L"ui.storage.resumeError") :
        TrFormat(L"ui.status.count", {std::to_wstring(count)}),
        TrFormat(L"ui.status.down", {Rate(downloadRate)}), TrFormat(L"ui.status.up", {Rate(uploadRate)})};
    for (int part = 0; part < 3; ++part)
        SendMessageW(status, SB_SETTEXTW, part, reinterpret_cast<LPARAM>(labels[part].c_str()));
    UpdateTransferDetails();
    if (transfers_.TakeDeleteError())
        MessageBox(Tr(L"ui.task.deleteError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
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
            snapshots_[row].progress, dark_);
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

void MainWindow::UpdateTransferDetails()
{
    const int row = ListView_GetNextItem(layout_.Find(L"ListViewTorrents"), -1, LVNI_SELECTED);
    UpdateTrackers(TaskAtRow(row));
    const auto headline = layout_.Find(L"LabelProgress");
    const auto legend = layout_.Find(L"LabelBlockLegend");
    const auto info = layout_.Find(L"MemoInfo");
    if (row < 0 || static_cast<std::size_t>(row) >= snapshots_.size()) {
        progress_.SetPieces({}, dark_);
        ::SetWindowTextW(headline, Tr(L"form.FormMain.LabelProgress.text"));
        ::SetWindowTextW(legend, L"");
        ::SetWindowTextW(info, Tr(L"form.FormMain.MemoInfo.text"));
        return;
    }
    const auto& task = snapshots_[row];
    auto pieces = transfers_.Pieces(task.taskIndex);
    const auto title = TrFormat(L"ui.transfer.heading", {Tr(task.state.c_str()), std::to_wstring(task.progress / 10000)});
    const auto key = pieces.empty() ? std::wstring{} : TrFormat(L"ui.transfer.pieces", {std::to_wstring(pieces.size())});
    const auto details = TrFormat(L"ui.transfer.details", {task.name, FormatSize(task.downloaded), FormatSize(task.size)});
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
        if (name == L"ToolButtonStart" || name == L"ToolButtonPause" ||
            name == L"ToolButtonRemove" || name == L"ToolButtonRemoveFiles")
            SendMessageW(layout_.Find(L"ToolBarMain"), TB_ENABLEBUTTON, command, MAKELPARAM(selected, 0));
        if (name == L"MenuItemStart" || name == L"MenuItemPause" || name == L"MenuItemRemove" ||
            name == L"MenuItemRemoveFiles" || name == L"MenuItemRecheck" || name == L"MenuItemFolder")
            EnableMenuItem(contextMenu_, command, MF_BYCOMMAND | (selected ? MF_ENABLED : MF_GRAYED));
    }
}

void MainWindow::SetSelectedRunning(bool running)
{
    try {
        for (int task : SelectedTasks()) transfers_.SetRunning(task, running);
        UpdateTransfers();
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.transfer.stateError"), Tr(L"form.FormMain.title"), MB_OK | MB_ICONERROR);
    }
}

LRESULT MainWindow::OnCommand(UINT, WPARAM wParam, LPARAM, BOOL& handled)
{
    const int id = LOWORD(wParam);
    if (id == queueUp || id == queueDown) {
        MoveSelectedTask(id == queueUp ? -1 : 1);
        return 0;
    }
    const auto* node = layout_.Command(id);
    if (!node) { handled = FALSE; return 0; }
    const auto name = node->name;
    if (name == L"MenuItemAdd" || name == L"ToolButtonAdd") OpenFileDialog();
    else if (name == L"MenuItemStart" || name == L"ToolButtonStart") SetSelectedRunning(true);
    else if (name == L"MenuItemPause" || name == L"ToolButtonPause") SetSelectedRunning(false);
    else if (name == L"MenuItemRemove" || name == L"ToolButtonRemove" ||
             name == L"MenuItemRemoveFiles" || name == L"ToolButtonRemoveFiles" ||
             name == L"MenuItemRecheck" || name == L"MenuItemFolder") RunTaskAction(name);
    else if (name == L"MenuItemAddLink") ShowReferenceDialog(m_hWnd, ReferenceWindow::AddLink, dark_);
    else if (name == L"MenuItemImport") {
        if (storageUnavailable_)
            MessageBox(Tr(L"ui.storage.unavailable"), Tr(L"form.FormMain.title"), MB_ICONERROR);
        else {
            ShowTaskImportDialog(m_hWnd, dark_, transfers_);
            UpdateTransfers();
        }
    }
    else if (name == L"MenuItemPreferences" || name == L"ToolButtonPreferences")
        ShowReferenceDialog(m_hWnd, ReferenceWindow::Preferences, dark_);
    else if (name == L"MenuItemAbout") ShowReferenceDialog(m_hWnd, ReferenceWindow::About, dark_);
    else if (name == L"MenuItemUpdate") {
        if (!LaunchUpdater())
            MessageBox(Tr(L"ui.update.launchError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
    }
    else if (name == L"MenuItemExit") PostMessage(WM_CLOSE);
    else if (name == L"MenuItemTheme" || name == L"ToolButtonTheme") {
        dark_ = !dark_;
        layout_.SetDark(dark_);
        menuAppearance_.Apply(m_hWnd, GetMenu(), contextMenu_, dark_);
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
                reinterpret_cast<LPARAM>(Tr(L"ui.transfer.refreshError")));
        }
    }
    return 0;
}
