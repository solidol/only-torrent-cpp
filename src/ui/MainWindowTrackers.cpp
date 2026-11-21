// +-----------------------------------------------------------------------+
// | EN  Updates the tracker tab from live announce results.               |
// | UK  Оновлює вкладку трекерів за поточними результатами звернень.      |
// +-----------------------------------------------------------------------+
#include "Localization.h"
#include "MainWindow.h"
#include <array>

namespace {
std::wstring FromUtf8(const std::string& text)
{
    const int size = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(length, L'\0');
    if (length) MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), length);
    return result;
}

const wchar_t* StateText(TrackerState state)
{
    switch (state) {
    case TrackerState::Announcing: return Tr(L"ui.tracker.announcing");
    case TrackerState::Responded: return Tr(L"ui.tracker.responded");
    case TrackerState::Failed: return Tr(L"ui.tracker.failed");
    case TrackerState::Disabled: return Tr(L"ui.tracker.disabled");
    case TrackerState::Waiting: return Tr(L"ui.tracker.waiting");
    }
    return Tr(L"ui.tracker.unavailable");
}
}

void MainWindow::UpdateTrackers(int task)
{
    const auto list = layout_.Find(L"ListViewTrackers");
    // The page is refreshed immediately on activation and then with each transfer snapshot.
    if (!::IsWindowVisible(list)) return;
    const auto trackers = transfers_.Trackers(task);
    for (int row = ListView_GetItemCount(list) - 1; row >= static_cast<int>(trackers.size()); --row)
        ListView_DeleteItem(list, row);
    for (int row = 0; row < static_cast<int>(trackers.size()); ++row) {
        const auto& tracker = trackers[row];
        const auto next = tracker.nextAnnounceSeconds ?
            TrFormat(L"ui.tracker.seconds", {std::to_wstring(*tracker.nextAnnounceSeconds)}) : Tr(L"ui.tracker.unavailable");
        std::array<std::wstring, 5> cells{FromUtf8(tracker.url), FromUtf8(tracker.endpoint),
            StateText(tracker.state), next, FromUtf8(tracker.message)};
        if (row == ListView_GetItemCount(list)) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.pszText = cells[0].data();
            if (ListView_InsertItem(list, &item) < 0) break;
        }
        for (int column = 0; column < static_cast<int>(cells.size()); ++column) {
            ListView_SetItemText(list, row, column, cells[column].data());
        }
    }
}
