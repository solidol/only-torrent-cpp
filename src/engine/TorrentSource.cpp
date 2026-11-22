// +-----------------------------------------------+
// | EN  Reads metadata from a local torrent file. |
// | UK  Зчитує метадані локального торрент-файлу. |
// +-----------------------------------------------+
#include "TorrentSource.h"
#include <fstream>
#include <stdexcept>
#include <vector>
#include <libtorrent/torrent_info.hpp>

namespace lt = libtorrent;

TorrentSource::TorrentSource(const std::filesystem::path& path)
{
    constexpr auto maxMetadataBytes = 16 * 1024 * 1024;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = file.tellg();
    if (length <= 0 || length > maxMetadataBytes)
        throw std::runtime_error("Invalid torrent file size");
    bytes_.resize(static_cast<std::size_t>(length));
    file.seekg(0);
    if (!file.read(bytes_.data(), static_cast<std::streamsize>(bytes_.size())))
        throw std::runtime_error("Cannot read torrent file");
    metadata_ = std::make_shared<lt::torrent_info>(lt::span<const char>(bytes_), lt::from_span);
}

std::wstring TorrentSource::Name() const
{
    return std::filesystem::u8path(metadata_->name()).wstring();
}

std::int64_t TorrentSource::Size() const { return metadata_->total_size(); }

std::string TorrentSource::InfoHash() const
{
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (const unsigned char byte : metadata_->info_hash().to_string()) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

std::vector<DownloadFile> TorrentSource::Files() const
{
    std::vector<DownloadFile> files;
    const auto& storage = metadata_->files();
    for (const auto index : storage.file_range()) {
        if (storage.pad_file_at(index)) continue;
        files.push_back({static_cast<int>(index), std::filesystem::u8path(storage.file_path(index)).wstring(),
            storage.file_size(index), 4, storage.file_offset(index)});
    }
    return files;
}
