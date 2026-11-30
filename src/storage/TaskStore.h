// +-------------------------------------------------------------------+
// | EN  Declares the persistent torrent task and resume store.        |
// | UK  Оголошує сховище задач торрентів і даних відновлення.         |
// +-------------------------------------------------------------------+
#pragma once
#include "../engine/DownloadPlan.h"
#include <filesystem>
#include <memory>

struct StoredTask {
    int id{};
    std::string hash;
    std::filesystem::path folder;
    DownloadPlan plan;
    bool running{};
    int order{};
    std::string resumeFile;
};

class TaskStore {
public:
    explicit TaskStore(std::filesystem::path profile);
    ~TaskStore();
    TaskStore(const TaskStore&) = delete;
    TaskStore& operator=(const TaskStore&) = delete;
    std::vector<StoredTask> Load(int& failed);
    int AllocateId();
    std::vector<char> ReadDht() const;
    void SaveDht(const std::vector<char>& bytes) const;
    std::filesystem::path Source(const StoredTask& task) const;
    void SetMetadataDirectory(const std::filesystem::path& folder);
    void SaveSource(const StoredTask& task, const std::vector<char>& bytes) const;
    void Save(const StoredTask& task) const;
    std::vector<char> Resume(const StoredTask& task) const;
    void SaveResume(StoredTask& task, const std::vector<char>& bytes) const;
    void Remove(const StoredTask& task) const;

private:
    struct Lock;
    std::filesystem::path Path(int id, const wchar_t* directory, const wchar_t* extension) const;
    std::filesystem::path profile_;
    std::filesystem::path metadataCopies_;
    std::unique_ptr<Lock> lock_;
    int lastId_{};
};
