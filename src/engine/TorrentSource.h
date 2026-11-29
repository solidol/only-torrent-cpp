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

struct TorrentDetails {
    std::wstring publisher, publisherUrl, creator, created, comment, webSeeds, trackers, hash;
};

namespace libtorrent { class torrent_info; }

class TorrentSource {
public:
    explicit TorrentSource(const std::filesystem::path& path);
    explicit TorrentSource(std::vector<char> bytes);
    std::wstring Name() const;
    std::int64_t Size() const;
    std::string InfoHash() const;
    TorrentDetails Details() const;
    std::vector<DownloadFile> Files() const;

private:
    friend class TorrentSession;
    std::shared_ptr<libtorrent::torrent_info> metadata_;
    std::vector<char> bytes_;
};
