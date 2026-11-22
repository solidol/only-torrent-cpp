// +--------------------------------------------+
// | EN  Declares local torrent metadata.       |
// | UK  Оголошує метадані локального торрента. |
// +--------------------------------------------+
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include "DownloadPlan.h"

namespace libtorrent { class torrent_info; }

class TorrentSource {
public:
    explicit TorrentSource(const std::filesystem::path& path);
    std::wstring Name() const;
    std::int64_t Size() const;
    std::string InfoHash() const;
    std::vector<DownloadFile> Files() const;

private:
    friend class TorrentSession;
    std::shared_ptr<libtorrent::torrent_info> metadata_;
    std::vector<char> bytes_;
};
