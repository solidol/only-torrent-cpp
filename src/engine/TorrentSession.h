// +---------------------------------------------------------------------+
// | EN  Declares torrent commands and snapshots for the application.   |
// | UK  Оголошує команди торрентів і знімки стану для застосунку.       |
// +---------------------------------------------------------------------+
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class TorrentSource;

struct TorrentSnapshot {
    std::wstring name, state;
    std::int64_t size{}, downloaded{}, remaining{}, uploaded{};
    int progress{}, seeds{}, peers{}, downloadRate{}, uploadRate{};
};

enum class TrackerState { Waiting, Announcing, Responded, Failed, Disabled };

struct TrackerSnapshot {
    std::string url, endpoint, message;
    TrackerState state{TrackerState::Waiting};
    std::optional<std::int64_t> nextAnnounceSeconds;
};

class TorrentSession {
public:
    TorrentSession();
    ~TorrentSession();
    int Add(const TorrentSource& source, const std::filesystem::path& folder, bool start);
    void SetRunning(int task, bool running);
    std::vector<TorrentSnapshot> Snapshot();
    std::vector<std::uint8_t> Pieces(int task);
    std::vector<TrackerSnapshot> Trackers(int task) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
