// +------------------------------------------------------------------------+
// | EN  Connects the import form to profile reading and task creation.     |
// | UK  Підключає форму імпорту до читання профілю та створення задач.     |
// +------------------------------------------------------------------------+
#pragma once
#include "FormLayout.h"
#include "../commands/TaskImport.h"
#include <future>

class TorrentSession;

class TaskImportDialog {
public:
    TaskImportDialog(HWND window, FormLayout& layout, TorrentSession& session);
    bool Command(std::wstring_view name, WORD notification);
    void Tick();
    void Notify(const NMHDR& notification);

private:
    void ResetSource();
    void Browse();
    void Read();
    void BeginImport();
    void FinishRead();
    void ImportNext();
    void Status(const wchar_t* key);

    HWND window_;
    FormLayout& layout_;
    TorrentSession& session_;
    ImportSource source_{ImportSource::BitComet};
    std::future<std::vector<ImportedTask>> read_;
    std::vector<ImportedTask> tasks_;
    std::vector<std::size_t> selection_;
    std::size_t cursor_{};
    int imported_{}, rejected_{};
    bool start_{}, verify_{}, updating_{};
};
