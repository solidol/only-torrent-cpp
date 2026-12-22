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
#include <cwchar>
#include <algorithm>
#include <iterator>
#include <string>

namespace {
enum TransferIcon {
    errorIcon = 1, playIcon = 2, pauseIcon = 3, queuedIcon = 8, checkingIcon = 9,
    downloadIcon = 11, completedIcon = 12, seedingIcon = 13
};
constexpr int statusColumn = 4;

int StatusIcon(std::wstring_view state)
{
    if (state == L"ui.transfer.error") return errorIcon;
    if (state == L"ui.transfer.paused") return pauseIcon;
    if (state == L"ui.transfer.queued") return queuedIcon;
    if (state == L"ui.transfer.checking") return checkingIcon;
    if (state == L"ui.transfer.completed") return completedIcon;
    if (state == L"ui.transfer.seeding") return seedingIcon;
    return downloadIcon;
}

std::wstring Rate(std::int64_t bytesPerSecond)
{
    return TrFormat(L"ui.rate", {std::to_wstring(bytesPerSecond / 1024)});
}
}

LRESULT MainWindow::OnClose(UINT, WPARAM reason, LPARAM, BOOL& handled)
{
    // The updater sends this WM_CLOSE parameter after the user approves installation.
    constexpr WPARAM updaterClose = 0x4F545550;
    handled = TRUE;
    if (confirmingClose_) return 0;
    if (reason == updaterClose) {
        handled = FALSE;
        return 0;
    }
    confirmingClose_ = true;
    const auto response = MessageBox(Tr(L"ui.exit.confirm"), Tr(L"ui.exit.title"),
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    confirmingClose_ = false;
    handled = response != IDYES;
    return 0;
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
        AddTorrent(source);
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.transfer.addError"),
            Tr(L"form.FormMain.title"), MB_OK | MB_ICONERROR);
    }
}

ULONG_PTR MainWindow::ProfileInstanceId()
{
    const auto profile = ProfileDirectory();
    if (profile.empty()) return 0;
    std::error_code error;
    auto path = std::filesystem::weakly_canonical(profile, error);
    if (error) path = profile.lexically_normal();
    auto key = path.wstring();
    CharUpperBuffW(key.data(), static_cast<DWORD>(key.size()));
    return static_cast<ULONG_PTR>(std::hash<std::wstring>{}(key) | 1);
}

bool MainWindow::ForwardArgument(const std::wstring& argument)
{
    const auto property = reinterpret_cast<HANDLE>(ProfileInstanceId());
    if (!property) return false;
    for (HWND window = FindWindowExW(nullptr, nullptr, L"OnlyTorrentCppMain", nullptr); window;
         window = FindWindowExW(nullptr, window, L"OnlyTorrentCppMain", nullptr)) {
        if (::GetPropW(window, L"OnlyTorrentCppProfile") != property) continue;
        DWORD process{};
        ::GetWindowThreadProcessId(window, &process);
        AllowSetForegroundWindow(process);
        const auto validSource = argument.size() <= 32767 &&
            (argument.compare(0, 7, L"magnet:") == 0 ||
             _wcsicmp(std::filesystem::path(argument).extension().c_str(), L".torrent") == 0);
        const std::wstring empty;
        const auto& payload = validSource ? argument : empty;
        COPYDATASTRUCT message{1, static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t)),
            const_cast<wchar_t*>(payload.c_str())};
        DWORD_PTR accepted{};
        SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&message),
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &accepted);
        // The profile already belongs to this window, including while a dialog is open.
        return true;
    }
    return false;
}

LRESULT MainWindow::OnShellCopy(UINT, WPARAM, LPARAM parameter, BOOL&)
{
    const auto* message = reinterpret_cast<const COPYDATASTRUCT*>(parameter);
    if (!message || message->dwData != 1 || !message->lpData ||
        message->cbData < sizeof(wchar_t) || message->cbData > sizeof(wchar_t) * 32768 ||
        message->cbData % sizeof(wchar_t)) return FALSE;
    const auto text = static_cast<const wchar_t*>(message->lpData);
    const auto length = message->cbData / sizeof(wchar_t) - 1;
    if (text[length] != L'\0') return FALSE;
    if (length && pendingShellArgument_.empty()) pendingShellArgument_.assign(text, length);
    PostMessage(WM_APP + 21);
    return TRUE;
}

LRESULT MainWindow::OnShellOpen(UINT, WPARAM, LPARAM, BOOL&)
{
    ActivateInstance();
    if (::IsWindowEnabled(m_hWnd) && !pendingShellArgument_.empty()) {
        auto argument = std::move(pendingShellArgument_);
        pendingShellArgument_.clear();
        OpenArgument(argument);
    }
    return 0;
}

void MainWindow::OpenArgument(const std::wstring& argument)
{
    if ((argument.compare(0, 7, L"magnet:") == 0)) { OpenLinkDialog(argument); return; }
    if (storageUnavailable_) return;
    const std::filesystem::path path(argument);
    if (_wcsicmp(path.extension().c_str(), L".torrent") != 0) return;
    try { AddTorrent(TorrentSource(path)); }
    catch (const std::exception&) {
        MessageBox(Tr(L"ui.transfer.addError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
    }
}

void MainWindow::OpenLinkDialog(const std::wstring& initial)
{
    if (storageUnavailable_) {
        MessageBox(Tr(L"ui.storage.unavailable"), Tr(L"form.FormMain.title"), MB_ICONERROR);
        return;
    }
    try {
        auto bytes = RequestTorrentLink(m_hWnd, dark_, transfers_, initial);
        if (!bytes.empty()) AddTorrent(TorrentSource(std::move(bytes)));
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.link.error"), Tr(L"form.FormMain.title"), MB_ICONERROR);
    }
}

void MainWindow::AddTorrent(const TorrentSource& source)
{
    const auto folders = LoadFolderPreferences();
    if (!folders.showDialog && !folders.downloads.empty()) {
        transfers_.Add(source, folders.downloads, folders.start);
        UpdateTransfers();
        return;
    }
    const auto destination = ChooseTorrentDestination(m_hWnd, dark_, source.Name(), source.Size(), source.Files(), source.Details());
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
    SampleSpeed(downloadRate, uploadRate);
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
        LVITEMW icon{};
        icon.mask = LVIF_IMAGE;
        icon.iItem = row;
        icon.iImage = task.running ? playIcon : pauseIcon;
        ListView_SetItem(list, &icon);
        icon.iSubItem = statusColumn;
        icon.iImage = StatusIcon(task.state);
        ListView_SetItem(list, &icon);
        std::wstring fields[]{L"", task.name, FormatSize(task.size),
            std::to_wstring(task.progress / 10000) + L"%", L"", std::to_wstring(task.seeds),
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
    if (!progressBars_) return CDRF_DODEFAULT;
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

void MainWindow::UpdateEventLog(int task)
{
    const auto memo = layout_.Find(L"MemoLog");
    if (!::IsWindowVisible(memo)) return;
    std::wstring lines;
    for (const auto& event : transfers_.Events(task)) {
        std::tm local{};
        wchar_t timestamp[24]{};
        if (localtime_s(&local, &event.time) == 0)
            std::wcsftime(timestamp, std::size(timestamp), L"%Y-%m-%d %H:%M:%S", &local);
        lines += timestamp;
        lines += L"  ";
        lines += Tr(event.messageKey.c_str());
        lines += L"\r\n";
    }
    if (lines == visibleLog_) return;
    visibleLog_ = std::move(lines);
    ::SetWindowTextW(memo, visibleLog_.c_str());
    ::SendMessageW(memo, EM_SETSEL, WPARAM(-1), -1);
    ::SendMessageW(memo, EM_SCROLLCARET, 0, 0);
}

void MainWindow::UpdateTransferDetails()
{
    const int row = ListView_GetNextItem(layout_.Find(L"ListViewTorrents"), -1, LVNI_SELECTED);
    UpdateTrackers(TaskAtRow(row));
    UpdatePeers(TaskAtRow(row));
    UpdateEventLog(TaskAtRow(row));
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
    else if (name == L"MenuItemAddLink") OpenLinkDialog();
    else if (name == L"MenuItemImport") {
        if (storageUnavailable_)
            MessageBox(Tr(L"ui.storage.unavailable"), Tr(L"form.FormMain.title"), MB_ICONERROR);
        else {
            ShowTaskImportDialog(m_hWnd, dark_, transfers_);
            UpdateTransfers();
        }
    }
    else if (name == L"MenuItemPreferences" || name == L"ToolButtonPreferences") {
        ShowPreferencesDialog(m_hWnd, dark_, transfers_);
        LoadAppearance();
    }
    else if (name == L"MenuItemHelpContents")
        MessageBox(Tr(L"ui.help.contents"), Tr(L"form.FormMain.MenuItemHelp.text"), MB_ICONINFORMATION);
    else if (name == L"MenuItemAbout") ShowReferenceDialog(m_hWnd, ReferenceWindow::About, dark_);
    else if (name == L"MenuItemUpdate") {
        if (!LaunchUpdater())
            MessageBox(Tr(L"ui.update.launchError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
    }
    else if (name == L"MenuItemExit") PostMessage(WM_CLOSE);
    else if (name == L"MenuItemTheme" || name == L"ToolButtonTheme") {
        systemTheme_ = false;
        SetDark(!dark_);
    } else {
        const HWND panel = name == L"MenuItemToolbar" ? layout_.Find(L"ToolBarMain") :
            name == L"MenuItemSidebar" ? layout_.Find(L"TreeViewSidebar") :
            name == L"MenuItemDetails" ? layout_.Find(L"PageControlDetails") : nullptr;
        if (panel) {
            const bool show = (::GetWindowLongPtrW(panel, GWL_STYLE) & WS_VISIBLE) == 0;
            ::ShowWindow(panel, show ? SW_SHOW : SW_HIDE);
            CheckMenuItem(GetMenu(), id, show ? MF_CHECKED : MF_UNCHECKED);
            layout_.Arrange();
            ArrangeUpdateNotice();
        }
    }
    return 0;
}

void MainWindow::ScanWatchFolder()
{
    if (storageUnavailable_) return;
    const auto folders = LoadFolderPreferences();
    if (!folders.watchEnabled || folders.watch.empty() || folders.downloads.empty()) {
        scannedFiles_.clear();
        return;
    }
    if (scannedFolder_ != folders.watch) {
        scannedFolder_ = folders.watch;
        scannedFiles_.clear();
    }
    namespace fs = std::filesystem;
    std::error_code error;
    for (fs::directory_iterator file(folders.watch, error), end; !error && file != end; file.increment(error)) {
        auto extension = file->path().extension().wstring();
        if (_wcsicmp(extension.c_str(), L".torrent") != 0) continue;
        std::error_code probe;
        if (!file->is_regular_file(probe)) continue;
        const auto modified = file->last_write_time(probe);
        if (probe) continue;
        const auto previous = scannedFiles_.find(file->path());
        if (previous != scannedFiles_.end() && previous->second == modified) continue;
        try {
            const TorrentSource source(file->path());
            if (!transfers_.HasTorrent(source.InfoHash()))
                transfers_.Add(source, folders.downloads, folders.start);
            scannedFiles_.insert_or_assign(file->path(), modified);
        } catch (const std::exception&) {
            // A copy in progress may become readable on the next scan.
        }
    }
}

LRESULT MainWindow::OnTimer(UINT, WPARAM timer, LPARAM, BOOL& handled)
{
    if (timer == updateTimer) {
        CheckForUpdate();
        handled = TRUE;
        return 0;
    }
    handled = timer == transferTimer;
    if (handled) {
        try {
            if (!pendingShellArgument_.empty() && ::IsWindowEnabled(m_hWnd)) {
                auto argument = std::move(pendingShellArgument_);
                pendingShellArgument_.clear();
                OpenArgument(argument);
            }
            RefreshUpdateNotice();
            ScanWatchFolder();
            UpdateTransfers();
        } catch (const std::exception&) {
            SendMessageW(layout_.Find(L"StatusBarMain"), SB_SETTEXTW, 0,
                reinterpret_cast<LPARAM>(Tr(L"ui.transfer.refreshError")));
        }
    }
    return 0;
}

void MainWindow::SetDark(bool value)
{
    if (value == dark_) return;
    dark_ = value;
    layout_.SetDark(dark_);
    ::InvalidateRect(layout_.Find(L"PaintBoxSpeed"), nullptr, FALSE);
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
}

void MainWindow::LoadAppearance()
{
    const auto folders = LoadFolderPreferences();
    progressBars_ = folders.progressBars;
    systemTheme_ = folders.systemTheme;
    BOOL handled{};
    OnSettingsChanged(0, 0, 0, handled);
    ::InvalidateRect(layout_.Find(L"ListViewTorrents"), nullptr, TRUE);
}

LRESULT MainWindow::OnSettingsChanged(UINT, WPARAM, LPARAM, BOOL& handled)
{
    handled = FALSE;
    if (systemTheme_) {
        DWORD light = 1, size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        SetDark(light == 0);
    }
    return 0;
}
