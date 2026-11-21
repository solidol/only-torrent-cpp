// +-----------------------------------------------------------------------+
// | EN  Manages transfers through the original C++ libtorrent API.       |
// | UK  Керує передаванням через оригінальний C++ API libtorrent.        |
// +-----------------------------------------------------------------------+
#include "TorrentSession.h"
#include "TorrentSource.h"
#include <stdexcept>
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_status.hpp>

namespace lt = libtorrent;

struct TorrentSession::State {
    lt::session session;
    std::vector<lt::torrent_handle> handles;
};

TorrentSession::TorrentSession() = default;
TorrentSession::~TorrentSession() = default;

int TorrentSession::Add(const TorrentSource& source, const std::filesystem::path& folder, bool start)
{
    if (folder.empty() || !folder.is_absolute() || !std::filesystem::is_directory(folder))
        throw std::runtime_error("The download folder must be an existing absolute path");
    if (!state_) state_ = std::make_unique<State>();
    lt::add_torrent_params parameters;
    parameters.ti = source.metadata_;
    parameters.save_path = folder.u8string();
    // Manual start and pause take precedence over the libtorrent queue.
    parameters.flags &= ~lt::torrent_flags::auto_managed;
    parameters.flags |= lt::torrent_flags::duplicate_is_error;
    if (start) parameters.flags &= ~lt::torrent_flags::paused;
    else parameters.flags |= lt::torrent_flags::paused;

    auto& handles = state_->handles;
    handles.reserve(handles.size() + 1);
    handles.push_back(state_->session.add_torrent(std::move(parameters)));
    return static_cast<int>(handles.size() - 1);
}

void TorrentSession::SetRunning(int task, bool running)
{
    auto& handle = state_->handles.at(task);
    if (running) handle.resume();
    else handle.pause();
}

std::vector<TorrentSnapshot> TorrentSession::Snapshot()
{
    if (!state_) return {};
    std::vector<lt::alert*> alerts;
    state_->session.pop_alerts(&alerts);
    std::vector<TorrentSnapshot> snapshots;
    snapshots.reserve(state_->handles.size());
    for (const auto& handle : state_->handles) {
        const auto status = handle.status(lt::torrent_handle::query_name);
        const wchar_t* activity = L"ui.transfer.downloading";
        if (status.errc) activity = L"ui.transfer.error";
        else if (status.flags & lt::torrent_flags::paused) activity = L"ui.transfer.paused";
        else if (status.state == lt::torrent_status::checking_files ||
                 status.state == lt::torrent_status::checking_resume_data) activity = L"ui.transfer.checking";
        else if (status.is_seeding) activity = L"ui.transfer.seeding";
        else if (status.is_finished) activity = L"ui.transfer.completed";
        snapshots.push_back({
            std::filesystem::u8path(status.name).wstring(), activity, status.total_wanted,
            status.total_wanted_done, status.total_wanted - status.total_wanted_done,
            status.all_time_upload, status.progress_ppm, status.num_seeds,
            status.num_peers, status.download_payload_rate, status.upload_payload_rate
        });
    }
    return snapshots;
}

std::vector<std::uint8_t> TorrentSession::Pieces(int task)
{
    if (!state_ || task < 0 || static_cast<std::size_t>(task) >= state_->handles.size()) return {};
    const auto status = state_->handles[task].status(lt::torrent_handle::query_pieces);
    const auto& bits = status.pieces;
    std::vector<std::uint8_t> pieces(bits.size());
    for (int i = 0; i < bits.size(); ++i)
        pieces[i] = bits[lt::piece_index_t(i)];
    return pieces;
}

std::vector<TrackerSnapshot> TorrentSession::Trackers(int task) const
{
    if (!state_ || task < 0 || static_cast<std::size_t>(task) >= state_->handles.size()) return {};
    const auto& handle = state_->handles[task];
    const bool paused = bool(handle.status(lt::status_flags_t{}).flags & lt::torrent_flags::paused);
    const auto entries = handle.trackers();
    const auto now = lt::clock_type::now();
    std::vector<TrackerSnapshot> snapshots;
    for (const auto& tracker : entries) {
        if (tracker.endpoints.empty()) {
            snapshots.push_back({tracker.url});
            continue;
        }
        for (const auto& endpoint : tracker.endpoints) {
            TrackerSnapshot snapshot{tracker.url};
            const auto address = endpoint.local_endpoint.address();
            snapshot.endpoint = address.is_v6() ? "[" + address.to_string() + "]" : address.to_string();
            snapshot.endpoint += ":" + std::to_string(endpoint.local_endpoint.port());
            if (!endpoint.enabled) snapshot.state = TrackerState::Disabled;
            else if (endpoint.updating) snapshot.state = TrackerState::Announcing;
            else if (endpoint.last_error || endpoint.fails) snapshot.state = TrackerState::Failed;
            else if (endpoint.start_sent) snapshot.state = TrackerState::Responded;

            if (endpoint.last_error) snapshot.message = endpoint.last_error.message();
            if (!endpoint.message.empty()) {
                if (!snapshot.message.empty()) snapshot.message += ": ";
                snapshot.message += endpoint.message;
            }
            if (!paused && endpoint.enabled && !endpoint.updating &&
                endpoint.next_announce != lt::time_point32::min() &&
                endpoint.next_announce != lt::time_point32::max()) {
                const auto earliest = (std::max)(endpoint.next_announce, endpoint.min_announce);
                if (earliest != lt::time_point32::max())
                    snapshot.nextAnnounceSeconds = (std::max)(std::int64_t{0}, lt::total_seconds(earliest - now));
            }
            snapshots.push_back(std::move(snapshot));
        }
    }
    return snapshots;
}
