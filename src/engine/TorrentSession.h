// +---------------------------------------------------------------------+
// | EN  Declares torrent commands and snapshots for the application.   |
// | UK  Оголошує команди торрентів і знімки стану для застосунку.       |
// +---------------------------------------------------------------------+
#pragma once
#include <cstdint>
#include <ctime>
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "DownloadPlan.h"

class TorrentSource;

enum class ProxyType { None, Socks5, Http };

struct ProxySettings {
    ProxyType type{};
    std::string host, username, password;
    int port{1080};
};

struct TransferLimits {
    static constexpr int maxRateKiB = 1048576;
    static constexpr int maxTasks = 10000;
    int downloadKiB{};
    int uploadKiB{};
    int tasks{5};
    int port{6881};
    bool dht{true};
    int downloads{5};
    ProxySettings proxy;
    std::string bootstrap{"dht.libtorrent.org:25401"};
};

struct TorrentSnapshot {
    std::wstring name, state;
    std::int64_t size{}, downloaded{}, remaining{}, uploaded{};
    int progress{}, seeds{}, peers{}, downloadRate{}, uploadRate{};
    int queuePosition{-1};
    int taskIndex{-1};
    bool completed{}, active{}, downloading{}, running{};
};

struct PeerSnapshot {
    std::string ip;
    std::array<unsigned char, 16> address{};
    std::size_t addressSize{};
    int downloadRate{}, uploadRate{};
};

struct TorrentEvent {
    std::time_t time{};
    std::wstring messageKey;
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
    int Add(const TorrentSource& source, const std::filesystem::path& folder, bool start,
        DownloadPlan plan = {});
    int Restore(const std::filesystem::path& profile);
    void SetRunning(int task, bool running);
    void Remove(int task, bool deleteFiles);
    void Recheck(int task);
    std::filesystem::path Folder(int task) const;
    std::filesystem::path FilePath(int task, int file, bool requireComplete) const;
    bool TakeDeleteError();
    std::vector<DownloadFile> Files(int task) const;
    void SetFilePriority(int task, int file, int priority);
    void ReorderFile(int task, int file, int direction);
    void MoveTask(int task, int direction);
    int QueuePosition(int task) const;
    bool StorageProblem() const;
    void SetLimits(TransferLimits limits);
    void SetMetadataDirectory(const std::filesystem::path& folder);
    void StartMagnet(const std::wstring& uri);
    std::vector<char> MagnetMetadata();
    void CancelMagnet();
    std::vector<TorrentEvent> Events(int task) const;
    bool HasTorrent(std::string_view hash) const;
    std::vector<TorrentSnapshot> Snapshot();
    std::vector<std::uint8_t> Pieces(int task);
    std::vector<PeerSnapshot> Peers(int task) const;
    std::vector<TrackerSnapshot> Trackers(int task) const;

private:
    struct State;
    std::unique_ptr<State> state_;
    TransferLimits limits_;
};
