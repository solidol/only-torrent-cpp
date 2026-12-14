// +--------------------------------------------------------------------+
// | EN  Handles torrent file search and bulk selection by file type.  |
// | UK  Обробляє пошук файлів і груповий вибір за типом.               |
// +--------------------------------------------------------------------+
#include "TorrentFilePicker.h"
#include "Localization.h"
#include <array>
#include <algorithm>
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
    : priorities_(files.size(), 4), layout_(layout), files_(files), selected_(files.size(), true)
{
    BuildTree();
    for (const auto& file : files_) groups_.push_back(FileGroup(file.name));
    for (const auto* name : groupNames)
        SendMessageW(layout_.Find(name), BM_SETSTYLE, BS_AUTO3STATE, FALSE);
    SendMessageW(layout_.Find(L"CheckBoxAll"), BM_SETSTYLE, BS_AUTO3STATE, FALSE);
    Refresh();
}

bool TorrentFilePicker::Command(std::wstring_view name, WORD notification)
{
    if (name == L"ComboFilePriority" && notification == CBN_SELCHANGE) {
        const auto combo = layout_.Find(L"ComboFilePriority");
        const auto choice = SendMessageW(combo, CB_GETCURSEL, 0, 0);
        const auto* node = SelectedNode();
        constexpr int levels[]{1, 2, 4, 6, 7};
        if (node && choice >= 0 && choice < 5) {
            for (const auto row : node->files) priorities_[row] = levels[choice];
            Summarize();
        }
        return true;
    }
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
    UpdateChecks();
    Summarize();
}

void TorrentFilePicker::BuildTree()
{
    nodes_.emplace_back();
    std::map<std::pair<std::size_t, std::wstring>, std::size_t> directories;
    for (std::size_t row = 0; row < files_.size(); ++row) {
        const std::filesystem::path path(files_[row].name);
        std::size_t parent = 0;
        for (const auto& part : path.parent_path()) {
            const auto [found, inserted] = directories.emplace(std::make_pair(parent, part.wstring()), nodes_.size());
            if (inserted) {
                nodes_[parent].children.push_back(nodes_.size());
                nodes_.emplace_back();
                nodes_.back().name = part.wstring();
            }
            parent = found->second;
            nodes_[parent].files.push_back(row);
            nodes_[parent].bytes += files_[row].size;
        }
        nodes_[parent].children.push_back(nodes_.size());
        nodes_.emplace_back();
        nodes_.back().name = path.filename().wstring();
        nodes_.back().files.push_back(row);
        nodes_.back().bytes = files_[row].size;
    }
}

bool TorrentFilePicker::InsertNode(std::size_t index, HTREEITEM parent, const std::wstring& query)
{
    auto& node = nodes_[index];
    if (!query.empty() && std::none_of(node.files.begin(), node.files.end(), [&](std::size_t row) {
            return Lower(files_[row].name).find(query) != std::wstring::npos;
        })) return false;
    auto label = node.name;
    TVINSERTSTRUCTW item{};
    item.hParent = parent;
    item.hInsertAfter = TVI_LAST;
    item.item.mask = TVIF_TEXT | TVIF_PARAM;
    item.item.pszText = label.data();
    item.item.lParam = static_cast<LPARAM>(index);
    const auto tree = layout_.Find(L"TreeTorrentFiles");
    node.item = TreeView_InsertItem(tree, &item);
    if (!node.item) return false;
    for (const auto child : node.children) InsertNode(child, node.item, query);
    if (!query.empty() && !node.children.empty()) TreeView_Expand(tree, node.item, TVE_EXPAND);
    return true;
}

void TorrentFilePicker::Refresh()
{
    const auto filter = layout_.Find(L"EditSearch");
    std::wstring query(GetWindowTextLengthW(filter) + 1, L'\0');
    query.resize(GetWindowTextW(filter, query.data(), static_cast<int>(query.size())));
    query = Lower(std::move(query));
    const auto tree = layout_.Find(L"TreeTorrentFiles");
    refreshing_ = true;
    SendMessageW(tree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(tree);
    for (auto& node : nodes_) node.item = nullptr;
    for (const auto index : nodes_[0].children) InsertNode(index, TVI_ROOT, query);
    refreshing_ = false;
    UpdateChecks();
    SendMessageW(tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree, nullptr, TRUE);
    Summarize();
}

void TorrentFilePicker::UpdateChecks()
{
    refreshing_ = true;
    const auto tree = layout_.Find(L"TreeTorrentFiles");
    for (const auto& node : nodes_) {
        if (!node.item) continue;
        const bool checked = std::all_of(node.files.begin(), node.files.end(),
            [&](std::size_t row) { return selected_[row]; });
        TreeView_SetCheckState(tree, node.item, checked);
    }
    refreshing_ = false;
}

void TorrentFilePicker::Notify(const NMHDR& notification)
{
    if (refreshing_) return;
    if (notification.hwndFrom != layout_.Find(L"TreeTorrentFiles")) return;
    if (notification.code == TVN_SELCHANGEDW) {
        UpdatePriorityControl();
        return;
    }
    if (notification.code != TVN_ITEMCHANGEDW) return;
    const auto& change = reinterpret_cast<const NMTVITEMCHANGE&>(notification);
    if (!((change.uStateOld ^ change.uStateNew) & TVIS_STATEIMAGEMASK) ||
        change.lParam <= 0 || static_cast<std::size_t>(change.lParam) >= nodes_.size()) return;
    const auto checked = (change.uStateNew & TVIS_STATEIMAGEMASK) == INDEXTOSTATEIMAGEMASK(2);
    for (const auto row : nodes_[change.lParam].files) selected_[row] = checked;
    UpdateChecks();
    Summarize();
}

void TorrentFilePicker::Summarize()
{
    int chosen = 0;
    std::int64_t bytes = 0;
    std::array<int, 4> totals{}, selected{};
    for (int row = 0; row < static_cast<int>(files_.size()); ++row) {
        ++totals[groups_[row]];
        if (selected_[row]) {
            ++chosen;
            ++selected[groups_[row]];
            bytes += files_[row].size;
        }
    }
    const auto tree = layout_.Find(L"TreeTorrentFiles");
    for (const auto& node : nodes_) {
        if (!node.item) continue;
        const auto priority = NodePriority(node);
        auto label = node.name + L"  (" + FormatSize(node.bytes) + L")  |  " +
            (priority < 0 ? Tr(L"ui.files.mixedPriority") : FilePriorityText(priority));
        TVITEMW item{};
        item.hItem = node.item;
        item.mask = TVIF_TEXT;
        item.pszText = label.data();
        TreeView_SetItem(tree, &item);
    }
    UpdatePriorityControl();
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
        FormatSize(bytes)});
    SetWindowTextW(layout_.Find(L"LabelSelection"), summary.c_str());
}

const TorrentFilePicker::Node* TorrentFilePicker::SelectedNode() const
{
    const auto tree = layout_.Find(L"TreeTorrentFiles");
    TVITEMW item{};
    item.hItem = TreeView_GetSelection(tree);
    item.mask = TVIF_PARAM;
    return item.hItem && TreeView_GetItem(tree, &item) && item.lParam > 0 &&
        static_cast<std::size_t>(item.lParam) < nodes_.size() ? &nodes_[item.lParam] : nullptr;
}

int TorrentFilePicker::NodePriority(const Node& node) const
{
    int priority = 0;
    for (const auto row : node.files) {
        if (!selected_[row]) continue;
        if (priority && priorities_[row] != priority) return -1;
        priority = priorities_[row];
    }
    return priority;
}

void TorrentFilePicker::UpdatePriorityControl()
{
    const auto combo = layout_.Find(L"ComboFilePriority");
    const auto* node = SelectedNode();
    EnableWindow(combo, node != nullptr);
    const auto priority = node ? NodePriority(*node) : 0;
    const int choice = priority <= 0 ? -1 : priority == 1 ? 0 :
        priority < 4 ? 1 : priority == 4 ? 2 : priority < 7 ? 3 : 4;
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(choice), 0);
}

DownloadPlan TorrentFilePicker::Plan() const
{
    DownloadPlan plan;
    for (std::size_t row = 0; row < files_.size(); ++row) {
        const int index = files_[row].index;
        plan.priorities.resize(index + 1, 0);
        plan.priorities[index] = selected_[row] ? priorities_[row] : 0;
    }
    plan.sequential = SendMessageW(layout_.Find(L"CheckBoxSequential"), BM_GETCHECK, 0, 0) == BST_CHECKED;
    return plan;
}
