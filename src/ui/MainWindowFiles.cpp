// +---------------------------------------------------------------------+
// | EN  Shows torrent files and handles file and queue commands.       |
// | UK  Показує файли торрента й обробляє команди файлів та черги.       |
// +---------------------------------------------------------------------+
#include "MainWindow.h"
#include "Localization.h"
#include <exception>

namespace {
const wchar_t* Priority(int value)
{
    if (value == 0) return Tr(L"ui.files.skip");
    if (value > 4) return Tr(L"ui.files.high");
    if (value < 4) return Tr(L"ui.files.low");
    return Tr(L"ui.files.normal");
}
}

void MainWindow::UpdateFiles(int task)
{
    const HWND list = layout_.Find(L"ListViewFiles");
    if (!::IsWindowVisible(list)) return;
    try {
        const auto files = task < 0 ? std::vector<DownloadFile>{} : transfers_.Files(task);
        ListView_DeleteAllItems(list);
        for (int row = 0; row < static_cast<int>(files.size()); ++row) {
            const auto& file = files[row];
            LVITEMW item{};
            item.mask = LVIF_TEXT | LVIF_PARAM;
            item.iItem = row;
            item.pszText = const_cast<wchar_t*>(file.name.c_str());
            item.lParam = file.index;
            if (ListView_InsertItem(list, &item) < 0) break;
            auto size = std::to_wstring(file.size);
            ListView_SetItemText(list, row, 1, size.data());
            ListView_SetItemText(list, row, 2, const_cast<wchar_t*>(Priority(file.priority)));
        }
    } catch (const std::exception&) {
        ListView_DeleteAllItems(list);
    }
}

void MainWindow::ShowFileCommands(POINT point)
{
    const auto list = layout_.Find(L"ListViewFiles");
    const int task = TaskAtRow(ListView_GetNextItem(layout_.Find(L"ListViewTorrents"), -1, LVNI_SELECTED));
    const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (task < 0 || row < 0) return;
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = row;
    if (!ListView_GetItem(list, &item)) return;
    const int file = static_cast<int>(item.lParam);
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    constexpr int skip = 1, low = 2, normal = 3, high = 4, earlier = 5, later = 6;
    AppendMenuW(menu, MF_STRING, skip, Tr(L"ui.files.skip"));
    AppendMenuW(menu, MF_STRING, low, Tr(L"ui.files.low"));
    AppendMenuW(menu, MF_STRING, normal, Tr(L"ui.files.normal"));
    AppendMenuW(menu, MF_STRING, high, Tr(L"ui.files.high"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (row == 0 ? MF_GRAYED : 0), earlier, Tr(L"ui.files.earlier"));
    AppendMenuW(menu, MF_STRING | (row == ListView_GetItemCount(list) - 1 ? MF_GRAYED : 0),
        later, Tr(L"ui.files.later"));
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0,
        m_hWnd, nullptr);
    DestroyMenu(menu);
    if (!command) return;
    try {
        if (command == earlier || command == later)
            transfers_.ReorderFile(task, file, command == earlier ? -1 : 1);
        else {
            constexpr int priorities[]{0, 1, 4, 7};
            transfers_.SetFilePriority(task, file, priorities[command - 1]);
        }
        UpdateFiles(task);
        for (int index = 0; index < ListView_GetItemCount(list); ++index) {
            item.iItem = index;
            if (ListView_GetItem(list, &item) && item.lParam == file) {
                ListView_SetItemState(list, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(list, index, FALSE);
                break;
            }
        }
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.files.updateError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
    }
}

void MainWindow::MoveSelectedTask(int direction)
{
    const auto list = layout_.Find(L"ListViewTorrents");
    const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (row < 0 || ListView_GetSelectedCount(list) != 1) return;
    try {
        transfers_.MoveTask(TaskAtRow(row), direction);
        UpdateTransfers();
    } catch (const std::exception&) {
        MessageBox(Tr(L"ui.queue.updateError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
    }
}
