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
    std::vector<char> bytes(static_cast<std::size_t>(length));
    file.seekg(0);
    if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("Cannot read torrent file");
    metadata_ = std::make_shared<lt::torrent_info>(lt::span<const char>(bytes), lt::from_span);
}

std::wstring TorrentSource::Name() const
{
    return std::filesystem::u8path(metadata_->name()).wstring();
}

std::int64_t TorrentSource::Size() const { return metadata_->total_size(); }
