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
    struct Node {
        std::wstring name;
        std::vector<std::size_t> children, files;
        HTREEITEM item{};
        std::int64_t bytes{};
    };
    void BuildTree();
    void Refresh();
    void UpdateChecks();
    bool InsertNode(std::size_t index, HTREEITEM parent, const std::wstring& query);
    std::vector<Node> nodes_;
    std::vector<int> priorities_;
    void Summarize();
    const Node* SelectedNode() const;
    int NodePriority(const Node& node) const;
    void UpdatePriorityControl();
    void SelectGroup(int group);

    FormLayout& layout_;
    const std::vector<DownloadFile>& files_;
    std::vector<bool> selected_;
    std::vector<int> groups_;
    bool refreshing_{};
};
