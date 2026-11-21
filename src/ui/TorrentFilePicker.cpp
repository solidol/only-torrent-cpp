// +--------------------------------------------------------------------+
// | EN  Handles torrent file search and bulk selection by file type.  |
// | UK  Обробляє пошук файлів і груповий вибір за типом.               |
// +--------------------------------------------------------------------+
#include "TorrentFilePicker.h"
#include "Localization.h"
#include <array>
#include <filesystem>

namespace {
constexpr const wchar_t* groupNames[]{L"CheckBoxVideo", L"CheckBoxAudio", L"CheckBoxImages", L"CheckBoxOther"};

std::wstring Lower(std::wstring text)
{
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

int FileGroup(const std::wstring& name)
{
    const auto ext = Lower(std::filesystem::path(name).extension().wstring());
    if (ext == L".mp4" || ext == L".mkv" || ext == L".avi" || ext == L".mov" ||
        ext == L".webm" || ext == L".wmv" || ext == L".m4v" || ext == L".ts") return 0;
    if (ext == L".mp3" || ext == L".flac" || ext == L".wav" || ext == L".ogg" ||
        ext == L".aac" || ext == L".m4a" || ext == L".opus") return 1;
    if (ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".gif" ||
        ext == L".webp" || ext == L".bmp" || ext == L".tiff" || ext == L".svg") return 2;
    return 3;
}
}

TorrentFilePicker::TorrentFilePicker(FormLayout& layout, const std::vector<DownloadFile>& files)
    : layout_(layout), files_(files), selected_(files.size(), true)
{
    const auto order = layout_.Find(L"ListViewOrder");
    for (int row = 0; row < static_cast<int>(files_.size()); ++row) {
        const auto& file = files_[row];
        groups_.push_back(FileGroup(file.name));
        auto number = std::to_wstring(row + 1);
        auto size = std::to_wstring(file.size);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.pszText = number.data();
        if (ListView_InsertItem(order, &item) >= 0) {
            ListView_SetItemText(order, row, 1, const_cast<wchar_t*>(file.name.c_str()));
            ListView_SetItemText(order, row, 2, size.data());
        }
    }
    for (const auto* name : groupNames)
        SendMessageW(layout_.Find(name), BM_SETSTYLE, BS_AUTO3STATE, FALSE);
    SendMessageW(layout_.Find(L"CheckBoxAll"), BM_SETSTYLE, BS_AUTO3STATE, FALSE);
    Refresh();
}

bool TorrentFilePicker::Command(std::wstring_view name, WORD notification)
{
    if (name == L"EditSearch" && notification == EN_CHANGE) {
        Refresh();
        return true;
    }
    if (notification != BN_CLICKED) return false;
    if (name == L"CheckBoxAll") {
        SelectGroup(-1);
        return true;
    }
    for (int group = 0; group < 4; ++group) {
        if (name != groupNames[group]) continue;
        SelectGroup(group);
        return true;
    }
    return false;
}

void TorrentFilePicker::SelectGroup(int group)
{
    bool select = false;
    for (std::size_t index = 0; index < selected_.size(); ++index)
        if ((group == -1 || groups_[index] == group) && !selected_[index]) select = true;
    for (std::size_t index = 0; index < selected_.size(); ++index)
        if (group == -1 || groups_[index] == group) selected_[index] = select;
    Refresh();
}

void TorrentFilePicker::Refresh()
{
    const auto filter = layout_.Find(L"EditSearch");
    std::wstring query(GetWindowTextLengthW(filter) + 1, L'\0');
    query.resize(GetWindowTextW(filter, query.data(), static_cast<int>(query.size())));
    query = Lower(std::move(query));
    const auto list = layout_.Find(L"ListViewFiles");
    refreshing_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    for (int index = 0; index < static_cast<int>(files_.size()); ++index) {
        const auto& file = files_[index];
        if (!query.empty() && Lower(file.name).find(query) == std::wstring::npos) continue;
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = ListView_GetItemCount(list);
        item.pszText = const_cast<wchar_t*>(file.name.c_str());
        item.lParam = index;
        const int row = ListView_InsertItem(list, &item);
        if (row < 0) break;
        auto size = std::to_wstring(file.size);
        auto extension = std::filesystem::path(file.name).extension().wstring();
        ListView_SetItemText(list, row, 1, size.data());
        ListView_SetItemText(list, row, 2, extension.data());
        ListView_SetCheckState(list, row, selected_[index]);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    refreshing_ = false;
    Summarize();
}

void TorrentFilePicker::Notify(const NMHDR& notification)
{
    if (refreshing_ || notification.code != LVN_ITEMCHANGED ||
        notification.hwndFrom != layout_.Find(L"ListViewFiles")) return;
    const auto& change = reinterpret_cast<const NMLISTVIEW&>(notification);
    if (change.iItem < 0 || !((change.uOldState ^ change.uNewState) & LVIS_STATEIMAGEMASK)) return;
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = change.iItem;
    if (ListView_GetItem(notification.hwndFrom, &item) &&
        static_cast<std::size_t>(item.lParam) < selected_.size()) {
        selected_[item.lParam] = (change.uNewState & LVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2);
        Summarize();
    }
}

void TorrentFilePicker::Summarize()
{
    int chosen = 0;
    std::int64_t bytes = 0;
    std::array<int, 4> totals{}, selected{};
    const auto order = layout_.Find(L"ListViewOrder");
    for (int row = 0; row < static_cast<int>(files_.size()); ++row) {
        ++totals[groups_[row]];
        if (selected_[row]) {
            ++chosen;
            ++selected[groups_[row]];
            bytes += files_[row].size;
        }
        ListView_SetItemText(order, row, 3, const_cast<wchar_t*>(
            Tr(selected_[row] ? L"ui.files.normal" : L"ui.files.skip")));
    }
    const auto state = [](int count, int total) {
        return count == 0 ? BST_UNCHECKED : count == total ? BST_CHECKED : BST_INDETERMINATE;
    };
    for (int group = 0; group < 4; ++group) {
        const auto button = layout_.Find(groupNames[group]);
        EnableWindow(button, totals[group] > 0);
        SendMessageW(button, BM_SETCHECK, state(selected[group], totals[group]), 0);
    }
    SendMessageW(layout_.Find(L"CheckBoxAll"), BM_SETCHECK, state(chosen, static_cast<int>(files_.size())), 0);
    const auto summary = TrFormat(L"ui.files.summary", {std::to_wstring(chosen), std::to_wstring(files_.size()),
        TrFormat(L"ui.bytes", {std::to_wstring(bytes)})});
    SetWindowTextW(layout_.Find(L"LabelSelection"), summary.c_str());
}

DownloadPlan TorrentFilePicker::Plan() const
{
    DownloadPlan plan;
    for (std::size_t row = 0; row < files_.size(); ++row) {
        const int index = files_[row].index;
        plan.priorities.resize(index + 1, 0);
        plan.priorities[index] = selected_[row] ? 4 : 0;
    }
    plan.sequential = SendMessageW(layout_.Find(L"CheckBoxSequential"), BM_GETCHECK, 0, 0) == BST_CHECKED;
    return plan;
}
