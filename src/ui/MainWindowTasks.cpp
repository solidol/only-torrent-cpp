// +-----------------------------------------------------------------------+
// | EN  Handles task actions, filters, counters and table sorting.        |
// | UK  Обробляє дії задач, фільтри, лічильники й сортування таблиці.     |
// +-----------------------------------------------------------------------+
#include "MainWindow.h"
#include "Localization.h"
#include <algorithm>
#include <exception>
#include <shellapi.h>

namespace {
bool InCategory(const TorrentSnapshot& task, int category)
{
    switch (category) {
    case 1: return task.downloading;
    case 2: return task.completed;
    case 3: return task.active;
    case 4: return !task.active;
    default: return true;
    }
}

bool Less(const TorrentSnapshot& left, const TorrentSnapshot& right, int column)
{
    switch (column) {
    case 0: return left.queuePosition < right.queuePosition;
    case 1: return CompareStringOrdinal(left.name.c_str(), -1, right.name.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    case 2: return left.size < right.size;
    case 3: return left.progress < right.progress;
    case 4: return CompareStringOrdinal(Tr(left.state.c_str()), -1, Tr(right.state.c_str()), -1, TRUE) == CSTR_LESS_THAN;
    case 5: return left.seeds < right.seeds;
    case 6: return left.peers < right.peers;
    case 7: return left.downloadRate < right.downloadRate;
    case 8: return left.uploadRate < right.uploadRate;
    case 9: return left.downloaded < right.downloaded;
    case 10: return left.remaining < right.remaining;
    case 11: return left.uploaded < right.uploaded;
    default: return false;
    }
}
}

int MainWindow::TaskAtRow(int row) const
{
    return row < 0 || static_cast<std::size_t>(row) >= snapshots_.size() ? -1 : snapshots_[row].taskIndex;
}

std::vector<int> MainWindow::SelectedTasks() const
{
    const auto list = layout_.Find(L"ListViewTorrents");
    std::vector<int> tasks;
    if (!list) return tasks;
    for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) >= 0;) {
        const int task = TaskAtRow(row);
        if (task >= 0) tasks.push_back(task);
    }
    return tasks;
}

void MainWindow::FilterAndSort(std::vector<TorrentSnapshot>& tasks)
{
    const auto tree = layout_.Find(L"TreeViewSidebar");
    const wchar_t* labels[]{L"ui.sidebar.all", L"ui.sidebar.downloading", L"ui.sidebar.completed",
        L"ui.sidebar.active", L"ui.sidebar.inactive", L"ui.sidebar.untagged"};
    int category = 0;
    for (auto item = TreeView_GetRoot(tree); item && category < 6; item = TreeView_GetNextSibling(tree, item), ++category) {
        const auto count = std::count_if(tasks.begin(), tasks.end(), [&](const auto& task) {
            return InCategory(task, category);
        });
        auto label = TrFormat(labels[category], {std::to_wstring(count)});
        TVITEMW update{};
        update.mask = TVIF_TEXT;
        update.hItem = item;
        update.pszText = label.data();
        TreeView_SetItem(tree, &update);
    }
    tasks.erase(std::remove_if(tasks.begin(), tasks.end(),
        [&](const auto& task) { return !InCategory(task, category_); }), tasks.end());
    if (sortColumn_ >= 0) {
        std::stable_sort(tasks.begin(), tasks.end(), [&](const auto& left, const auto& right) {
            return descending_ ? Less(right, left, sortColumn_) : Less(left, right, sortColumn_);
        });
    }
}

void MainWindow::OpenTaskFolder(int task)
{
    if (task < 0) return;
    try {
        const auto folder = transfers_.Folder(task);
        if (std::filesystem::is_directory(folder) &&
            reinterpret_cast<INT_PTR>(ShellExecuteW(m_hWnd, L"open", folder.c_str(), nullptr,
                nullptr, SW_SHOWNORMAL)) > 32) return;
    } catch (const std::exception&) {
        // Path resolution and Explorer launch use the same localized failure message.
    }
    MessageBox(Tr(L"ui.task.folderError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
}

void MainWindow::RunTaskAction(std::wstring_view command)
{
    auto tasks = SelectedTasks();
    if (tasks.empty()) return;
    if (command == L"MenuItemFolder") {
        OpenTaskFolder(tasks.front());
        return;
    }
    const auto title = Tr(L"form.FormMain.title");
    try {
        if (command == L"MenuItemRecheck") {
            for (int task : tasks) transfers_.Recheck(task);
        } else {
            const bool deleteFiles = command == L"MenuItemRemoveFiles" || command == L"ToolButtonRemoveFiles";
            const auto prompt = TrFormat(deleteFiles ? L"ui.task.confirmDelete" : L"ui.task.confirmRemove",
                {std::to_wstring(tasks.size())});
            if (MessageBox(prompt.c_str(), title, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
            const auto list = layout_.Find(L"ListViewTorrents");
            ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
            std::sort(tasks.rbegin(), tasks.rend());
            for (int task : tasks) transfers_.Remove(task, deleteFiles);
        }
        UpdateTransfers();
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.task.actionError"), title, MB_ICONERROR);
    }
}
