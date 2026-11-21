// +-------------------------------------------------------------------------+
// | EN  Tracks selected torrent files independently of the visible list.  |
// | UK  Зберігає вибір файлів торрента незалежно від видимого списку.       |
// +-------------------------------------------------------------------------+
#pragma once
#include "FormLayout.h"
#include "../engine/DownloadPlan.h"

class TorrentFilePicker {
public:
    TorrentFilePicker(FormLayout& layout, const std::vector<DownloadFile>& files);
    bool Command(std::wstring_view name, WORD notification);
    void Notify(const NMHDR& notification);
    DownloadPlan Plan() const;

private:
    void Refresh();
    void Summarize();
    void SelectGroup(int group);

    FormLayout& layout_;
    const std::vector<DownloadFile>& files_;
    std::vector<bool> selected_;
    std::vector<int> groups_;
    bool refreshing_{};
};
