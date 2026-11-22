// +------------------------------------------------------------------------+
// | EN  Handles import preview, selection, progress and per-task results.  |
// | UK  Обробляє перегляд, вибір, прогрес і результат імпорту задач.        |
// +------------------------------------------------------------------------+
#include "TaskImportDialog.h"
#include "Localization.h"
#include "../engine/TorrentSession.h"
#include "../engine/TorrentSource.h"
#include <chrono>
#include <commdlg.h>
#include <exception>
#include <stdexcept>
#include <thread>

TaskImportDialog::TaskImportDialog(HWND window, FormLayout& layout, TorrentSession& session)
    : window_(window), layout_(layout), session_(session)
{
    const auto list = layout_.Find(L"ListViewTasks");
    ListView_SetExtendedListViewStyleEx(list, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES);
    ResetSource();
    SetTimer(window_, 1, 50, nullptr);
}

void TaskImportDialog::Status(const wchar_t* key)
{
    SetWindowTextW(layout_.Find(L"LabelStatus"), Tr(key));
}

void TaskImportDialog::ResetSource()
{
    source_ = SendMessageW(layout_.Find(L"ComboBoxSource"), CB_GETCURSEL, 0, 0) == 1 ?
        ImportSource::UTorrent : ImportSource::BitComet;
    auto path = DefaultImportFile(source_).make_preferred();
    SetWindowTextW(layout_.Find(L"EditSource"), path.c_str());
    tasks_.clear();
    ListView_DeleteAllItems(layout_.Find(L"ListViewTasks"));
    EnableWindow(layout_.Find(L"ButtonImport"), FALSE);
    Status(L"ui.import.ready");
}

void TaskImportDialog::Browse()
{
    wchar_t path[32768]{};
    std::wstring filter(Tr(source_ == ImportSource::BitComet ? L"ui.import.xmlFilter" : L"ui.import.datFilter"));
    filter.append(source_ == ImportSource::BitComet ? L"\0*.xml\0" : L"\0*.dat\0", 7);
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = window_;
    dialog.lpstrFile = path;
    dialog.nMaxFile = ARRAYSIZE(path);
    dialog.lpstrFilter = filter.c_str();
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (GetOpenFileNameW(&dialog)) SetWindowTextW(layout_.Find(L"EditSource"), path);
}

void TaskImportDialog::Read()
{
    if (read_.valid() || !selection_.empty()) return;
    const auto edit = layout_.Find(L"EditSource");
    std::wstring path(GetWindowTextLengthW(edit) + 1, L'\0');
    path.resize(GetWindowTextW(edit, path.data(), static_cast<int>(path.size())));
    tasks_.clear();
    ListView_DeleteAllItems(layout_.Find(L"ListViewTasks"));
    EnableWindow(layout_.Find(L"ButtonImport"), FALSE);
    // The reader captures the path and result channel only. Closing a dialog never blocks on it.
    std::promise<std::vector<ImportedTask>> result;
    auto future = result.get_future();
    std::thread([source = source_, path = std::filesystem::path(path), result = std::move(result)]() mutable {
        try { result.set_value(ReadImportedTasks(source, path)); }
        catch (...) { result.set_exception(std::current_exception()); }
    }).detach();
    read_ = std::move(future);
    for (const auto* name : {L"ComboBoxSource", L"EditSource", L"ButtonBrowse", L"ButtonRead"})
        EnableWindow(layout_.Find(name), FALSE);
    Status(L"ui.import.reading");
}

void TaskImportDialog::FinishRead()
{
    for (const auto* name : {L"ComboBoxSource", L"EditSource", L"ButtonBrowse", L"ButtonRead"})
        EnableWindow(layout_.Find(name), TRUE);
    try { tasks_ = read_.get(); }
    catch (const std::exception&) { Status(L"ui.import.readError"); return; }
    if (tasks_.empty()) { Status(L"ui.import.empty"); return; }
    const auto list = layout_.Find(L"ListViewTasks");
    updating_ = true;
    bool available = false;
    for (int row = 0; row < static_cast<int>(tasks_.size()); ++row) {
        const auto& task = tasks_[row];
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.pszText = const_cast<wchar_t*>(task.name.c_str());
        if (ListView_InsertItem(list, &item) < 0) break;
        ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(task.content.c_str()));
        ListView_SetItemText(list, row, 2, const_cast<wchar_t*>(Tr(task.error ? task.error : L"ui.import.valid")));
        if (!task.error) {
            ListView_SetCheckState(list, row, TRUE);
            available = true;
        }
    }
    updating_ = false;
    EnableWindow(layout_.Find(L"ButtonImport"), available);
    Status(L"ui.import.preview");
}

void TaskImportDialog::BeginImport()
{
    if (read_.valid() || !selection_.empty()) return;
    const auto list = layout_.Find(L"ListViewTasks");
    for (int row = 0; row < ListView_GetItemCount(list); ++row)
        if (!tasks_[row].error && ListView_GetCheckState(list, row)) selection_.push_back(row);
    if (selection_.empty()) { Status(L"ui.import.pick"); return; }
    start_ = SendMessageW(layout_.Find(L"CheckBoxAutoStart"), BM_GETCHECK, 0, 0) == BST_CHECKED;
    verify_ = SendMessageW(layout_.Find(L"CheckBoxVerifyFiles"), BM_GETCHECK, 0, 0) == BST_CHECKED;
    for (const auto* name : {L"ComboBoxSource", L"EditSource", L"ButtonBrowse", L"ButtonRead", L"ButtonImport",
        L"ListViewTasks", L"CheckBoxAutoStart", L"CheckBoxVerifyFiles"})
        EnableWindow(layout_.Find(name), FALSE);
    const auto progress = layout_.Find(L"ProgressBarImport");
    SendMessageW(progress, PBM_SETRANGE32, 0, static_cast<LPARAM>(selection_.size()));
    Status(L"ui.import.importing");
}

void TaskImportDialog::ImportNext()
{
    const auto row = selection_[cursor_++];
    auto& task = tasks_[row];
    const wchar_t* result = L"ui.import.added";
    int added = -1;
    try {
        const TorrentSource source(task.torrent);
        if (source.InfoHash() != task.hash) throw std::runtime_error("Torrent changed before import");
        if (session_.HasTorrent(task.hash)) result = L"ui.import.duplicate";
        else {
            added = session_.Add(source, task.folder, start_, task.plan);
            if (verify_ && !start_) session_.Recheck(added);
        }
    } catch (const std::exception&) {
        result = added >= 0 ? L"ui.import.verifyError" : L"ui.import.addError";
    }
    if (added >= 0) ++imported_;
    else ++rejected_;
    ListView_SetItemText(layout_.Find(L"ListViewTasks"), static_cast<int>(row), 2, const_cast<wchar_t*>(Tr(result)));
    SendMessageW(layout_.Find(L"ProgressBarImport"), PBM_SETPOS, cursor_, 0);
    if (cursor_ == selection_.size()) {
        const auto summary = TrFormat(L"ui.import.summary", {std::to_wstring(imported_), std::to_wstring(rejected_)});
        SetWindowTextW(layout_.Find(L"LabelStatus"), summary.c_str());
        for (const auto* name : {L"ComboBoxSource", L"EditSource", L"ButtonBrowse", L"ButtonRead", L"ListViewTasks",
            L"CheckBoxAutoStart", L"CheckBoxVerifyFiles"}) EnableWindow(layout_.Find(name), TRUE);
        selection_.clear();
        cursor_ = 0;
        imported_ = rejected_ = 0;
    }
}

bool TaskImportDialog::Command(std::wstring_view name, WORD notification)
{
    try {
        if (name == L"ComboBoxSource" && notification == CBN_SELCHANGE) ResetSource();
        else if (name == L"EditSource" && notification == EN_CHANGE) {
            tasks_.clear();
            ListView_DeleteAllItems(layout_.Find(L"ListViewTasks"));
            EnableWindow(layout_.Find(L"ButtonImport"), FALSE);
        } else if (name == L"ButtonBrowse") Browse();
        else if (name == L"ButtonRead") Read();
        else if (name == L"ButtonImport") BeginImport();
        else return false;
    } catch (const std::exception&) { Status(L"ui.import.readError"); }
    return true;
}

void TaskImportDialog::Notify(const NMHDR& notification)
{
    if (updating_ || !selection_.empty() || notification.code != LVN_ITEMCHANGED ||
        notification.hwndFrom != layout_.Find(L"ListViewTasks")) return;
    const auto& item = reinterpret_cast<const NMLISTVIEW&>(notification);
    if (item.iItem < 0 || static_cast<std::size_t>(item.iItem) >= tasks_.size()) return;
    if (tasks_[item.iItem].error && ListView_GetCheckState(notification.hwndFrom, item.iItem)) {
        updating_ = true;
        ListView_SetCheckState(notification.hwndFrom, item.iItem, FALSE);
        updating_ = false;
    }
}

void TaskImportDialog::Tick()
{
    if (read_.valid() && read_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) FinishRead();
    if (!selection_.empty()) ImportNext();
}
