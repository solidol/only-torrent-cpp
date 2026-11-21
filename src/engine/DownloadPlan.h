// +------------------------------------------------------------------+
// | EN  Describes file choices and ordering for a torrent download. |
// | UK  Описує вибір і порядок файлів для завантаження торрента.     |
// +------------------------------------------------------------------+
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct DownloadPlan {
    std::vector<int> priorities;
    std::vector<int> order;
    bool sequential{};
};

struct DownloadFile {
    int index;
    std::wstring name;
    std::int64_t size;
    int priority;
};
