// +-----------------------------------------------+
// | EN  Reads metadata from a local torrent file. |
// | UK  Зчитує метадані локального торрент-файлу. |
// +-----------------------------------------------+
#include "TorrentSource.h"
#include <fstream>
#include <stdexcept>
#include <vector>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/bdecode.hpp>
#include <libtorrent/announce_entry.hpp>
#include <ctime>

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

TorrentSource::TorrentSource(std::vector<char> bytes) : bytes_(std::move(bytes))
{
    if (bytes_.empty() || bytes_.size() > 16 * 1024 * 1024)
        throw std::runtime_error("Invalid torrent metadata size");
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

TorrentDetails TorrentSource::Details() const
{
    const auto wide = [](auto value) {
        try { return std::filesystem::u8path(value.begin(), value.end()).wstring(); }
        catch (const std::exception&) { return std::wstring{}; }
    };
    TorrentDetails result;
    result.hash = wide(InfoHash());
    result.creator = wide(metadata_->creator());
    result.comment = wide(metadata_->comment());
    const auto created = metadata_->creation_date();
    std::tm utc{};
    wchar_t date[32]{};
    if (created > 0 && gmtime_s(&utc, &created) == 0)
        std::wcsftime(date, 32, L"%Y-%m-%d %H:%M UTC", &utc);
    result.created = date;
    for (const auto& seed : metadata_->web_seeds()) result.webSeeds += wide(seed.url) + L"\r\n";
    for (const auto& tracker : metadata_->trackers()) result.trackers += wide(tracker.url) + L"\r\n";
    lt::error_code error;
    const auto root = lt::bdecode(bytes_, error);
    if (!error && root.type() == lt::bdecode_node::dict_t) {
        result.publisher = wide(root.dict_find_string_value("publisher"));
        result.publisherUrl = wide(root.dict_find_string_value("publisher-url"));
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
