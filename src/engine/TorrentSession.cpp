// +-----------------------------------------------------------------------+
// | EN  Manages transfers through the original C++ libtorrent API.       |
// | UK  Керує передаванням через оригінальний C++ API libtorrent.        |
// +-----------------------------------------------------------------------+
#include "TorrentSession.h"
#include "TorrentSource.h"
#include "../storage/TaskStore.h"
#include <algorithm>
#include <chrono>
#include <deque>
#include <numeric>
#include <stdexcept>
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/bdecode.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/write_resume_data.hpp>

namespace lt = libtorrent;

namespace {
void NormalizePlan(DownloadPlan& plan, const lt::file_storage& storage)
{
    plan.priorities.resize(storage.num_files(), 4);
    std::vector<bool> visited(storage.num_files());
    for (const auto file : storage.file_range()) {
        const int index = static_cast<int>(file);
        plan.priorities[index] = storage.pad_file_at(file) ? 0 : std::clamp(plan.priorities[index], 0, 7);
    }
    if (plan.order.empty()) return;
    plan.order.erase(std::remove_if(plan.order.begin(), plan.order.end(), [&](int index) {
        if (index < 0 || index >= storage.num_files() || visited[index] ||
            storage.pad_file_at(lt::file_index_t(index))) return true;
        visited[index] = true;
        return false;
    }), plan.order.end());
    for (const auto file : storage.file_range())
        if (!visited[static_cast<int>(file)] && !storage.pad_file_at(file))
            plan.order.push_back(static_cast<int>(file));
}

int InitialTier(const DownloadPlan& plan, const lt::file_storage& storage)
{
    int lowest = 8, highest = 0;
    for (const auto file : storage.file_range()) {
        const auto priority = plan.priorities[static_cast<int>(file)];
        if (!priority || !storage.file_size(file)) continue;
        lowest = std::min(lowest, priority);
        highest = std::max(highest, priority);
    }
    return highest > lowest ? highest : 0;
}

std::vector<lt::download_priority_t> Priorities(const DownloadPlan& plan, int tier)
{
    std::vector<lt::download_priority_t> priorities;
    for (const auto value : plan.priorities)
        priorities.emplace_back(static_cast<std::uint8_t>(!tier || value == tier ? value : 0));
    return priorities;
}

}

namespace {
lt::settings_pack SessionLimits(const TransferLimits& limits)
{
    lt::settings_pack settings;
    settings.set_int(lt::settings_pack::download_rate_limit, limits.downloadKiB * 1024);
    settings.set_int(lt::settings_pack::upload_rate_limit, limits.uploadKiB * 1024);
    settings.set_int(lt::settings_pack::alert_mask, static_cast<int>(
        lt::alert_category::error | lt::alert_category::status | lt::alert_category::storage));
    settings.set_int(lt::settings_pack::active_limit, limits.tasks);
    settings.set_int(lt::settings_pack::active_downloads, std::min(limits.downloads, limits.tasks));
    settings.set_int(lt::settings_pack::active_seeds, limits.tasks);
    settings.set_bool(lt::settings_pack::dont_count_slow_torrents, false);

    const auto port = std::to_string(limits.port);
    settings.set_str(lt::settings_pack::listen_interfaces, "0.0.0.0:" + port + ",[::]:" + port);
    // Resolve tracker and peer names at the proxy whenever it is configured.
    const auto& proxy = limits.proxy;
    using Pack = lt::settings_pack;
    const bool authenticated = !proxy.username.empty();
    const auto type = proxy.type == ProxyType::Socks5 ? (authenticated ? Pack::socks5_pw : Pack::socks5) :
        proxy.type == ProxyType::Http ? (authenticated ? Pack::http_pw : Pack::http) : Pack::none;
    const bool direct = proxy.type == ProxyType::None;
    settings.set_bool(Pack::enable_dht, limits.dht && proxy.type != ProxyType::Http);
    settings.set_str(Pack::dht_bootstrap_nodes, direct ? limits.bootstrap : "");
    settings.set_bool(Pack::enable_lsd, direct);
    settings.set_bool(Pack::enable_upnp, direct);
    settings.set_bool(Pack::enable_natpmp, direct);
    settings.set_bool(Pack::enable_incoming_tcp, direct);
    settings.set_bool(Pack::enable_incoming_utp, direct);
    settings.set_bool(Pack::enable_outgoing_utp, proxy.type != ProxyType::Http);
    settings.set_int(Pack::proxy_type, type);
    settings.set_int(Pack::proxy_port, proxy.port);
    settings.set_str(Pack::proxy_hostname, proxy.host);
    settings.set_str(Pack::proxy_username, proxy.username);
    settings.set_str(Pack::proxy_password, proxy.password);
    settings.set_bool(Pack::proxy_hostnames, true);
    settings.set_bool(Pack::proxy_peer_connections, true);
    settings.set_bool(Pack::proxy_tracker_connections, true);
    return settings;
}

lt::dht::dht_state DecodeDht(const std::vector<char>& bytes)
{
    if (bytes.empty()) return {};
    lt::error_code error;
    const auto decoded = lt::bdecode(bytes, error);
    if (error || decoded.type() != lt::bdecode_node::dict_t) return {};
    return lt::read_session_params(decoded, lt::session::save_dht_state).dht_state;
}

bool HasDhtNodes(const lt::dht::dht_state& state)
{
    return !state.nodes.empty() || !state.nodes6.empty();
}

lt::session_params SessionParameters(const TransferLimits& limits, const TaskStore* store)
{
    lt::session_params params(SessionLimits(limits));
    if (store) params.dht_state = DecodeDht(store->ReadDht());
    return params;
}
}

struct TorrentSession::State {
    explicit State(const TransferLimits& limits, std::unique_ptr<TaskStore> taskStore = {})
        : store(std::move(taskStore)), session(SessionParameters(limits, store.get())) {}
    struct Entry {
        lt::torrent_handle handle;
        StoredTask task;
        std::vector<lt::piece_index_t> deadlines;
        bool resumePending{};
        int tier{};
        std::deque<TorrentEvent> events;
    };
    std::unique_ptr<TaskStore> store;
    lt::session session;
    lt::torrent_handle magnet;
    std::vector<Entry> entries;
    std::chrono::steady_clock::time_point nextSave{};
    bool storageProblem{};
    bool deleteError{};

    int Add(std::shared_ptr<lt::torrent_info> info, StoredTask task, lt::add_torrent_params parameters);
    void Save(const StoredTask& task);
    void ApplyQueue();
    void ApplyOrder(Entry& entry);
    void ApplyTier(Entry& entry, std::int64_t& size, std::int64_t& downloaded);
    void PollAlerts();
    void Checkpoint(bool closing);
    void SaveDht();
};

TorrentSession::TorrentSession() = default;

void TorrentSession::StartMagnet(const std::wstring& uri)
{
    if (!state_) state_ = std::make_unique<State>(limits_);
    CancelMagnet();
    auto parameters = lt::parse_magnet_uri(std::filesystem::path(uri).u8string());
    parameters.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
    parameters.flags |= lt::torrent_flags::upload_mode | lt::torrent_flags::duplicate_is_error;
    parameters.save_path = std::filesystem::temp_directory_path().u8string();
    state_->magnet = state_->session.add_torrent(std::move(parameters));
}

std::vector<char> TorrentSession::MagnetMetadata()
{
    if (!state_ || !state_->magnet.is_valid()) return {};
    const auto metadata = state_->magnet.torrent_file();
    if (!metadata) return {};
    lt::create_torrent torrent(*metadata);
    for (const auto& tracker : state_->magnet.trackers()) torrent.add_tracker(tracker.url, tracker.tier);
    std::vector<char> bytes;
    lt::bencode(std::back_inserter(bytes), torrent.generate());
    CancelMagnet();
    return bytes;
}

void TorrentSession::CancelMagnet()
{
    if (!state_ || !state_->magnet.is_valid()) return;
    state_->session.remove_torrent(state_->magnet);
    state_->magnet = {};
}

void TorrentSession::SetLimits(TransferLimits limits)
{
    if (state_ && limits_.dht && (!limits.dht || limits.proxy.type == ProxyType::Http)) state_->SaveDht();
    limits_ = std::move(limits);
    if (state_) state_->session.apply_settings(SessionLimits(limits_));
}
TorrentSession::~TorrentSession()
{
    if (state_ && state_->store) {
        try { state_->Checkpoint(true); }
        catch (const std::exception&) {}
    }
}

int TorrentSession::State::Add(std::shared_ptr<lt::torrent_info> info, StoredTask task,
    lt::add_torrent_params parameters)
{
    if (task.folder.empty() || !task.folder.is_absolute() || !std::filesystem::is_directory(task.folder))
        throw std::runtime_error("The download folder must be an existing absolute path");
    NormalizePlan(task.plan, info->files());
    parameters.ti = std::move(info);
    parameters.save_path = task.folder.u8string();
    const int tier = InitialTier(task.plan, parameters.ti->files());
    parameters.file_priorities = Priorities(task.plan, tier);
    parameters.download_limit = std::clamp(task.plan.downloadKiB, 0, TransferLimits::maxRateKiB) * 1024;
    parameters.upload_limit = std::clamp(task.plan.uploadKiB, 0, TransferLimits::maxRateKiB) * 1024;
    for (const auto& [index, name] : task.plan.renamedFiles) {
        if (index < 0 || index >= parameters.ti->num_files() || !SafeTorrentPath(std::filesystem::u8path(name)))
            throw std::runtime_error("Invalid imported file mapping");
        parameters.renamed_files[lt::file_index_t(index)] = name;
    }
    if (task.plan.overrideTrackers || !task.plan.trackers.empty()) {
        parameters.flags |= lt::torrent_flags::override_trackers;
        parameters.trackers = task.plan.trackers;
    }
    // File choices from JSON take precedence over old piece priorities in fast-resume.
    parameters.piece_priorities.clear();
    parameters.flags |= lt::torrent_flags::duplicate_is_error | lt::torrent_flags::paused;
    parameters.flags &= ~(lt::torrent_flags::auto_managed | lt::torrent_flags::sequential_download);
    if (task.running) parameters.flags |= lt::torrent_flags::auto_managed;
    if (task.plan.sequential) parameters.flags |= lt::torrent_flags::sequential_download;
    parameters.flags &= ~(lt::torrent_flags::disable_dht | lt::torrent_flags::disable_pex | lt::torrent_flags::super_seeding);
    if (task.plan.disableDht) parameters.flags |= lt::torrent_flags::disable_dht;
    if (task.plan.disablePex) parameters.flags |= lt::torrent_flags::disable_pex;
    if (task.plan.superSeed) parameters.flags |= lt::torrent_flags::super_seeding;

    entries.reserve(entries.size() + 1);
    auto handle = session.add_torrent(std::move(parameters));
    entries.push_back({std::move(handle), std::move(task), {}, false, tier, {}});
    return static_cast<int>(entries.size() - 1);
}

int TorrentSession::Add(const TorrentSource& source, const std::filesystem::path& folder, bool start,
    DownloadPlan plan)
{
    if (!state_) state_ = std::make_unique<State>(limits_);
    const int id = state_->store ? state_->store->AllocateId() : static_cast<int>(state_->entries.size()) + 1;
    const int row = state_->Add(source.metadata_, {id, source.InfoHash(), folder,
        std::move(plan), start, id}, lt::add_torrent_params{});
    if (state_->store) {
        const auto& task = state_->entries[row].task;
        try {
            state_->store->SaveSource(task, source.bytes_);
            state_->store->Save(task);
        } catch (...) {
            state_->session.remove_torrent(state_->entries[row].handle);
            state_->entries.pop_back();
            throw;
        }
    }
    state_->ApplyQueue();
    return row;
}

void TorrentSession::SetMetadataDirectory(const std::filesystem::path& folder)
{
    if (state_ && state_->store) state_->store->SetMetadataDirectory(folder);
}

int TorrentSession::Restore(const std::filesystem::path& profile)
{
    if (profile.empty() || state_) return 0;
    auto state = std::make_unique<State>(limits_, std::make_unique<TaskStore>(profile));
    int failures = 0;
    for (auto& task : state->store->Load(failures)) {
        try {
            const TorrentSource source(state->store->Source(task));
            if (source.InfoHash() != task.hash) throw std::runtime_error("Task source changed");
            auto bytes = state->store->Resume(task);
            lt::error_code error;
            auto resume = bytes.empty() ? lt::add_torrent_params{} : lt::read_resume_data(bytes, error);
            if (error || (!bytes.empty() && resume.info_hash != source.metadata_->info_hash()))
                resume = lt::add_torrent_params{};
            state->Add(source.metadata_, std::move(task), std::move(resume));
        } catch (const std::exception&) { ++failures; }
    }
    state->ApplyQueue();
    state_ = std::move(state);
    return failures;
}

void TorrentSession::State::Save(const StoredTask& task)
{
    if (store) store->Save(task);
}

void TorrentSession::State::ApplyQueue()
{
    std::vector<std::size_t> sorted(entries.size());
    std::iota(sorted.begin(), sorted.end(), std::size_t{});
    std::stable_sort(sorted.begin(), sorted.end(), [&](auto a, auto b) {
        return entries[a].task.order < entries[b].task.order;
    });
    for (const auto index : sorted) entries[index].handle.queue_position_bottom();
}

int TorrentSession::QueuePosition(int task) const
{
    return static_cast<int>(state_->entries.at(task).handle.queue_position());
}

void TorrentSession::MoveTask(int task, int direction)
{
    auto& current = state_->entries.at(task);
    const int currentPosition = QueuePosition(task);
    if (currentPosition < 0) return;
    auto next = state_->entries.end();
    int nearestDistance = static_cast<int>(state_->entries.size()) + 1;
    for (auto entry = state_->entries.begin(); entry != state_->entries.end(); ++entry) {
        const int position = static_cast<int>(entry->handle.queue_position());
        if (position < 0) continue;
        const int distance = (position - currentPosition) * direction;
        if (distance > 0 && distance < nearestDistance) {
            next = entry;
            nearestDistance = distance;
        }
    }
    if (next == state_->entries.end()) return;
    auto former = current.task, latter = next->task;
    std::swap(former.order, latter.order);
    state_->Save(former);
    try { state_->Save(latter); }
    catch (...) {
        try { state_->Save(current.task); }
        catch (...) { state_->storageProblem = true; }
        throw;
    }
    current.task.order = former.order;
    next->task.order = latter.order;
    state_->ApplyQueue();
}

std::vector<DownloadFile> TorrentSession::Files(int task) const
{
    const auto& entry = state_->entries.at(task);
    const auto info = entry.handle.torrent_file();
    if (!info) return {};
    std::vector<DownloadFile> files;
    const auto& storage = info->files();
    const auto append = [&](lt::file_index_t file) {
        const int index = static_cast<int>(file);
        if (!storage.pad_file_at(file)) {
            const auto mapped = entry.task.plan.renamedFiles.find(index);
            const auto path = mapped == entry.task.plan.renamedFiles.end() ? storage.file_path(file) : mapped->second;
            files.push_back({index, std::filesystem::u8path(path).wstring(),
                storage.file_size(file), entry.task.plan.priorities[index]});
        }
    };
    if (entry.task.plan.order.empty()) {
        for (const auto file : storage.file_range()) append(file);
    } else {
        for (int file : entry.task.plan.order) append(lt::file_index_t(file));
    }
    return files;
}

void TorrentSession::SetFilePriority(int task, int file, int priority)
{
    if (priority < 0 || priority > 7) throw std::out_of_range("File priority");
    auto& entry = state_->entries.at(task);
    const auto info = entry.handle.torrent_file();
    if (!info || file < 0 || file >= info->num_files() ||
        info->files().pad_file_at(lt::file_index_t(file))) return;
    auto changed = entry.task;
    changed.plan.priorities.at(file) = priority;
    state_->Save(changed);
    entry.task.plan = std::move(changed.plan);
    entry.handle.clear_piece_deadlines();
    entry.deadlines.clear();
    entry.tier = -1;
    std::int64_t size{}, downloaded{};
    state_->ApplyTier(entry, size, downloaded);
}

void TorrentSession::ReorderFile(int task, int file, int direction)
{
    auto& entry = state_->entries.at(task);
    auto changed = entry.task;
    auto& order = changed.plan.order;
    if (order.empty())
        for (const auto& item : Files(task)) order.push_back(item.index);
    const auto position = std::find(order.begin(), order.end(), file);
    if (position == order.end()) return;
    const auto target = position - order.begin() + direction;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(order.size())) return;
    std::iter_swap(position, order.begin() + target);
    state_->Save(changed);
    entry.task.plan = std::move(changed.plan);
    state_->ApplyOrder(entry);
}

void TorrentSession::State::ApplyTier(Entry& entry, std::int64_t& size, std::int64_t& downloaded)
{
    const auto info = entry.handle.torrent_file();
    if (!info) return;
    const auto& storage = info->files();
    int tier = 0;
    if (InitialTier(entry.task.plan, storage)) {
        std::vector<std::int64_t> progress;
        entry.handle.file_progress(progress, lt::torrent_handle::piece_granularity);
        size = downloaded = 0;
        for (const auto file : storage.file_range()) {
            const auto index = static_cast<std::size_t>(static_cast<int>(file));
            const auto priority = entry.task.plan.priorities[index];
            if (!priority) continue;
            const auto bytes = storage.file_size(file);
            const auto done = index < progress.size() ? std::min(bytes, progress[index]) : 0;
            size += bytes;
            downloaded += done;
            if (done < bytes) tier = std::max(tier, priority);
        }
    }
    if (tier == entry.tier) return;
    entry.handle.clear_piece_deadlines();
    entry.deadlines.clear();
    entry.handle.prioritize_files(Priorities(entry.task.plan, tier));
    entry.tier = tier;
}

void TorrentSession::State::ApplyOrder(Entry& entry)
{
    if (entry.task.plan.order.empty()) return;
    const auto info = entry.handle.torrent_file();
    if (!info) return;
    const auto status = entry.handle.status(lt::torrent_handle::query_pieces);
    const auto& storage = info->files();
    std::vector<lt::piece_index_t> wanted;
    // Keep a bounded deadline window in the first unfinished file. Normal peer
    // scheduling can still make progress elsewhere when those pieces are unavailable.
    for (const int index : entry.task.plan.order) {
        const lt::file_index_t file(index);
        const auto level = entry.task.plan.priorities[index];
        if (level == 0 || (entry.tier && level != entry.tier) || storage.file_size(file) == 0) continue;
        const auto first = storage.map_file(file, 0, 1).piece;
        const auto last = storage.map_file(file, storage.file_size(file) - 1, 1).piece;
        for (auto piece = first; piece <= last && wanted.size() < 8; ++piece) {
            if (static_cast<int>(piece) >= status.pieces.size()) break;
            if (!status.pieces[piece]) wanted.push_back(piece);
        }
        if (!wanted.empty()) break;
    }
    if (wanted == entry.deadlines) return;
    entry.handle.clear_piece_deadlines();
    for (std::size_t index = 0; index < wanted.size(); ++index)
        entry.handle.set_piece_deadline(wanted[index], static_cast<int>(index) * 200);
    entry.deadlines = std::move(wanted);
}

bool TorrentSession::StorageProblem() const { return state_ && state_->storageProblem; }

bool TorrentSession::HasTorrent(std::string_view hash) const
{
    return state_ && std::any_of(state_->entries.begin(), state_->entries.end(),
        [&](const auto& entry) { return entry.task.hash == hash; });
}

std::vector<TorrentEvent> TorrentSession::Events(int task) const
{
    if (!state_ || task < 0 || static_cast<std::size_t>(task) >= state_->entries.size()) return {};
    const auto& events = state_->entries[task].events;
    return {events.begin(), events.end()};
}

void TorrentSession::State::PollAlerts()
{
    std::vector<lt::alert*> alerts;
    session.pop_alerts(&alerts);
    for (const auto* alert : alerts) {
        const auto record = [&](const lt::torrent_alert& source, const wchar_t* key) {
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& item) {
                return item.handle == source.handle;
            });
            if (entry == entries.end()) return;
            auto& events = entry->events;
            if (events.size() == 200) events.pop_front();
            events.push_back({std::time(nullptr), key});
        };
        if (const auto* finished = lt::alert_cast<lt::torrent_finished_alert>(alert))
            record(*finished, L"ui.event.finished");
        else if (const auto* checked = lt::alert_cast<lt::torrent_checked_alert>(alert))
            record(*checked, L"ui.event.checked");
        else if (const auto* error = lt::alert_cast<lt::torrent_error_alert>(alert))
            record(*error, L"ui.event.error");
        if (lt::alert_cast<lt::torrent_delete_failed_alert>(alert)) deleteError = true;
        const auto saved = lt::alert_cast<lt::save_resume_data_alert>(alert);
        const auto failed = lt::alert_cast<lt::save_resume_data_failed_alert>(alert);
        if (!saved && !failed) continue;
        const auto& handle = saved ? saved->handle : failed->handle;
        for (auto& entry : entries) {
            if (entry.handle != handle) continue;
            entry.resumePending = false;
            if (saved && store) {
                try { store->SaveResume(entry.task, lt::write_resume_data_buf(saved->params)); }
                catch (const std::exception&) { storageProblem = true; }
            }
            break;
        }
    }
}

void TorrentSession::State::SaveDht()
{
    if (!store || !session.is_dht_running()) return;
    try {
        lt::entry data;
        session.save_state(data, lt::session::save_dht_state);
        std::vector<char> bytes;
        lt::bencode(std::back_inserter(bytes), data);
        // A short or offline run may not discover any nodes. Preserve useful older endpoints.
        if (!HasDhtNodes(DecodeDht(bytes)) && HasDhtNodes(DecodeDht(store->ReadDht()))) return;
        store->SaveDht(bytes);
    } catch (const std::exception&) {
        storageProblem = true;
    }
}

void TorrentSession::State::Checkpoint(bool closing)
{
    SaveDht();
    nextSave = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    for (auto& entry : entries) {
        if (entry.resumePending || (!closing && !entry.handle.need_save_resume_data())) continue;
        entry.handle.save_resume_data(closing ? lt::torrent_handle::flush_disk_cache : lt::resume_data_flags_t{});
        entry.resumePending = true;
    }
    if (!closing) return;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::any_of(entries.begin(), entries.end(), [](const auto& entry) { return entry.resumePending; }) &&
           std::chrono::steady_clock::now() < deadline) {
        session.wait_for_alert(lt::milliseconds(100));
        PollAlerts();
    }
}

void TorrentSession::SetRunning(int task, bool running)
{
    auto& entry = state_->entries.at(task);
    auto changed = entry.task;
    changed.running = running;
    state_->Save(changed);
    entry.task.running = running;
    if (running) {
        entry.handle.unset_flags(lt::torrent_flags::stop_when_ready);
        entry.handle.set_flags(lt::torrent_flags::auto_managed);
    }
    else {
        entry.handle.unset_flags(lt::torrent_flags::auto_managed);
        entry.handle.pause();
    }
    state_->ApplyQueue();
}

void TorrentSession::Remove(int task, bool deleteFiles)
{
    auto& entry = state_->entries.at(task);
    if (state_->store) state_->store->Remove(entry.task);
    state_->session.remove_torrent(entry.handle,
        deleteFiles ? lt::session_handle::delete_files : lt::remove_flags_t{});
    state_->entries.erase(state_->entries.begin() + task);
}

void TorrentSession::Recheck(int task)
{
    SetRunning(task, false);
    auto& handle = state_->entries.at(task).handle;
    handle.force_recheck();
    // Arm the stop only after leaving the ready state, as in the reference client.
    handle.set_flags(lt::torrent_flags::stop_when_ready);
    handle.resume();
    state_->ApplyQueue();
}

std::filesystem::path TorrentSession::FilePath(int task, int file, bool requireComplete) const
{
    const auto& entry = state_->entries.at(task);
    const auto info = entry.handle.torrent_file();
    if (!info || file < 0 || file >= info->num_files()) return {};
    const lt::file_index_t index(file);
    const auto& storage = info->files();
    if (storage.pad_file_at(index)) return {};
    if (requireComplete && storage.file_size(index)) {
        std::vector<std::int64_t> progress;
        entry.handle.file_progress(progress, lt::torrent_handle::piece_granularity);
        if (static_cast<std::size_t>(file) >= progress.size() || progress[file] < storage.file_size(index))
            return {};
    }
    const auto mapped = entry.task.plan.renamedFiles.find(file);
    const auto relative = std::filesystem::u8path(
        mapped == entry.task.plan.renamedFiles.end() ? storage.file_path(index) : mapped->second);
    return SafeTorrentPath(relative) ? entry.task.folder / relative : std::filesystem::path{};
}

std::filesystem::path TorrentSession::Folder(int task) const
{
    const auto& folder = state_->entries.at(task).task.folder;
    const auto files = Files(task);
    if (files.empty()) return folder;
    const auto firstParent = std::filesystem::path(files.front().name).parent_path();
    if (files.size() == 1) return folder / firstParent;
    if (firstParent.empty()) return folder;

    const auto root = *firstParent.begin();
    for (const auto& file : files) {
        const auto parent = std::filesystem::path(file.name).parent_path();
        if (parent.empty() || *parent.begin() != root) return folder;
    }
    return folder / root;
}

bool TorrentSession::TakeDeleteError()
{
    return state_ && std::exchange(state_->deleteError, false);
}

std::vector<TorrentSnapshot> TorrentSession::Snapshot()
{
    if (!state_) return {};
    state_->PollAlerts();
    if (state_->store && std::chrono::steady_clock::now() >= state_->nextSave) state_->Checkpoint(false);
    std::vector<TorrentSnapshot> snapshots;
    snapshots.reserve(state_->entries.size());
    for (auto& entry : state_->entries) {
        const auto status = entry.handle.status(lt::torrent_handle::query_name);
        auto size = status.total_wanted, downloaded = status.total_wanted_done;
        state_->ApplyTier(entry, size, downloaded);
        state_->ApplyOrder(entry);
        const auto completed = status.is_finished && downloaded >= size;
        const int progress = size > 0 ? static_cast<int>(1000000.0 * downloaded / size) : status.progress_ppm;
        const wchar_t* activity = L"ui.transfer.downloading";
        if (status.errc) activity = L"ui.transfer.error";
        else if (status.state == lt::torrent_status::checking_files ||
                 status.state == lt::torrent_status::checking_resume_data) activity = L"ui.transfer.checking";
        else if (!entry.task.running) activity = L"ui.transfer.paused";
        else if (status.flags & lt::torrent_flags::paused) activity = L"ui.transfer.queued";
        else if (completed && status.is_seeding) activity = L"ui.transfer.seeding";
        else if (completed) activity = L"ui.transfer.completed";
        snapshots.push_back({
            std::filesystem::u8path(status.name).wstring(), activity, size,
            downloaded, size - downloaded,
            status.all_time_upload, progress, status.num_seeds,
            status.num_peers, status.download_payload_rate, status.upload_payload_rate,
            static_cast<int>(status.queue_position), static_cast<int>(snapshots.size()),
            completed, status.download_payload_rate > 0 || status.upload_payload_rate > 0,
            status.state == lt::torrent_status::downloading && !(status.flags & lt::torrent_flags::paused), entry.task.running
        });
    }
    return snapshots;
}

std::vector<std::uint8_t> TorrentSession::Pieces(int task)
{
    if (!state_ || task < 0 || static_cast<std::size_t>(task) >= state_->entries.size()) return {};
    const auto status = state_->entries[task].handle.status(lt::torrent_handle::query_pieces);
    const auto& bits = status.pieces;
    std::vector<std::uint8_t> pieces(bits.size());
    for (int i = 0; i < bits.size(); ++i)
        pieces[i] = bits[lt::piece_index_t(i)];
    return pieces;
}

std::vector<PeerSnapshot> TorrentSession::Peers(int task) const
{
    if (!state_ || task < 0 || static_cast<std::size_t>(task) >= state_->entries.size()) return {};
    std::vector<lt::peer_info> connected;
    state_->entries[task].handle.get_peer_info(connected);
    std::vector<PeerSnapshot> result;
    for (const auto& peer : connected) {
        if (peer.flags & (lt::peer_info::connecting | lt::peer_info::handshake)) continue;
        const auto address = peer.ip.address();
        PeerSnapshot item;
        item.ip = address.to_string();
        item.downloadRate = peer.payload_down_speed;
        item.uploadRate = peer.payload_up_speed;
        if (address.is_v4()) {
            const auto bytes = address.to_v4().to_bytes();
            std::copy(bytes.begin(), bytes.end(), item.address.begin());
            item.addressSize = bytes.size();
        } else {
            const auto ipv6 = address.to_v6();
            const auto bytes = ipv6.to_bytes();
            const auto first = ipv6.is_v4_mapped() ? bytes.begin() + 12 : bytes.begin();
            std::copy(first, bytes.end(), item.address.begin());
            item.addressSize = static_cast<std::size_t>(bytes.end() - first);
        }
        result.push_back(std::move(item));
    }
    std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) { return left.ip < right.ip; });
    return result;
}

std::vector<TrackerSnapshot> TorrentSession::Trackers(int task) const
{
    if (!state_ || task < 0 || static_cast<std::size_t>(task) >= state_->entries.size()) return {};
    const auto& handle = state_->entries[task].handle;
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
