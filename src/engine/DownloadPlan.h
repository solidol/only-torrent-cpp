// +------------------------------------------------------------------+
// | EN  Describes file choices and ordering for a torrent download. |
// | UK  Описує вибір і порядок файлів для завантаження торрента.     |
// +------------------------------------------------------------------+
#pragma once
#include <cstdint>
#include <map>
#include <filesystem>
#include <string>
#include <vector>

struct DownloadPlan {
    std::vector<int> priorities;
    std::vector<int> order;
    bool sequential{};
    bool overrideTrackers{}, disableDht{}, disablePex{}, superSeed{};
    int downloadKiB{}, uploadKiB{};
    std::map<int, std::string> renamedFiles;
    std::vector<std::string> trackers;
};

struct DownloadFile {
    int index;
    std::wstring name;
    std::int64_t size;
    int priority;
    std::int64_t offset{};
};

bool SafeTorrentPath(const std::filesystem::path& path);
