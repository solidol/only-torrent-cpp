// +--------------------------------------------------------------+
// | EN  Shows connected peers for the selected torrent.          |
// | UK  Показує підключених пірів вибраного торента.               |
// +--------------------------------------------------------------+
#include "MainWindow.h"
#include "Localization.h"

void MainWindow::UpdatePeers(int task)
{
    const auto list = layout_.Find(L"ListViewPeers");
    if (!::IsWindowVisible(list)) return;
    peerCountries_.Attach(list);
    const auto peers = transfers_.Peers(task);
    for (int row = ListView_GetItemCount(list) - 1; row >= static_cast<int>(peers.size()); --row)
        ListView_DeleteItem(list, row);
    for (int row = 0; row < static_cast<int>(peers.size()); ++row) {
        const auto& peer = peers[row];
        std::wstring ip(peer.ip.begin(), peer.ip.end());
        auto country = peerCountries_.Find(peer.address.data(), peer.addressSize);
        const int flag = peerCountries_.Flag(country);
        if (country.empty()) country = Tr(L"ui.peers.unknown");
        LVITEMW item{};
        item.iItem = row;
        item.mask = LVIF_TEXT;
        item.pszText = ip.data();
        if (row == ListView_GetItemCount(list)) {
            if (ListView_InsertItem(list, &item) < 0) break;
        } else ListView_SetItem(list, &item);
        item.iSubItem = 1;
        item.mask |= LVIF_IMAGE;
        item.iImage = flag;
        item.pszText = country.data();
        ListView_SetItem(list, &item);
    }
}
