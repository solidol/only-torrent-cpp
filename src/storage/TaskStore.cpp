// +---------------------------------------------------------------------+
// | EN  Writes task JSON, torrent copies and binary resume information. |
// | UK  Записує JSON задач, копії торрентів і бінарні дані відновлення. |
// +---------------------------------------------------------------------+
#include "TaskStore.h"
#include <windows.h>
#include <objbase.h>
#include <boost/json/src.hpp>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {
namespace fs = std::filesystem;
namespace json = boost::json;

std::wstring Generation()
{
    GUID guid{};
    wchar_t text[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, text, ARRAYSIZE(text)))
        throw std::runtime_error("Create task generation");
    return std::wstring(text + 1, 36);
}

bool ManagedResume(int id, std::string_view name)
{
    const auto prefix = std::to_string(id) + '.';
    constexpr std::string_view extension = ".resume";
    if (name.size() != prefix.size() + 36 + extension.size() ||
        name.substr(0, prefix.size()) != prefix ||
        name.substr(name.size() - extension.size()) != extension) return false;
    const auto token = name.substr(prefix.size(), 36);
    return token.find_first_not_of("0123456789abcdefABCDEF-") == std::string_view::npos;
}

std::vector<char> Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = file.tellg();
    if (length <= 0 || length > 64 * 1024 * 1024) return {};
    std::vector<char> bytes(static_cast<std::size_t>(length));
    file.seekg(0);
    if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return {};
    return bytes;
}

void Write(const fs::path& path, std::string_view bytes, bool backup)
{
    auto temporary = path;
    temporary += L"." + Generation() + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Create task file");
    DWORD written{};
    const bool success = bytes.size() <= MAXDWORD &&
        (bytes.empty() || WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)) &&
        written == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    auto previous = path;
    previous += L".bak";
    const bool replaced = success && (backup ?
        ReplaceFileW(path.c_str(), temporary.c_str(), previous.c_str(), 0, nullptr, nullptr) :
        MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
    if (!replaced) {
        DeleteFileW(temporary.c_str());
        throw std::runtime_error("Commit task file");
    }
}

void DecodeList(const json::object& object, const char* key, std::vector<int>& destination)
{
    for (const auto& item : object.at(key).as_array()) {
        const auto value = item.as_int64();
        if (value < 0 || value > (std::numeric_limits<int>::max)())
            throw std::runtime_error("Invalid task file list");
        destination.push_back(static_cast<int>(value));
    }
}

StoredTask Decode(const fs::path& path, int id)
{
    const auto bytes = Read(path);
    if (bytes.empty()) throw std::runtime_error("Empty task description");
    const auto value = json::parse(json::string_view(bytes.data(), bytes.size()));
    const auto& data = value.as_object();
    const auto& hash = data.at("infoHash").as_string();
    const auto& folder = data.at("savePath").as_string();
    const auto order = data.at("queueOrder").as_int64();
    if (data.at("schemaVersion").as_int64() != 1 || hash.size() != 40 ||
        hash.find_first_not_of("0123456789abcdef") != json::string::npos ||
        order < 0 || order > (std::numeric_limits<int>::max)())
        throw std::runtime_error("Invalid task description");
    StoredTask task{id, std::string(hash.data(), hash.size()),
        fs::u8path(folder.begin(), folder.end()), {}, data.at("running").as_bool(), static_cast<int>(order)};
    task.plan.sequential = data.at("sequential").as_bool();
    const auto enabled = [&](const char* key) {
        const auto* value = data.if_contains(key);
        return value && value->is_bool() && value->as_bool();
    };
    task.plan.overrideTrackers = enabled("overrideTrackers");
    task.plan.disableDht = enabled("disableDht");
    task.plan.disablePex = enabled("disablePex");
    task.plan.superSeed = enabled("superSeed");
    DecodeList(data, "filePriorities", task.plan.priorities);
    DecodeList(data, "fileOrder", task.plan.order);
    if (const auto rate = data.if_contains("taskDownloadKiB"))
        if (rate->is_int64() && rate->as_int64() >= 0 && rate->as_int64() <= 1048576)
            task.plan.downloadKiB = static_cast<int>(rate->as_int64());
    if (const auto rate = data.if_contains("taskUploadKiB"))
        if (rate->is_int64() && rate->as_int64() >= 0 && rate->as_int64() <= 1048576)
            task.plan.uploadKiB = static_cast<int>(rate->as_int64());
    if (const auto paths = data.if_contains("renamedFiles")) {
        for (const auto& entry : paths->as_object()) {
            const auto key = entry.key();
            int index{};
            const auto decoded = std::from_chars(key.data(), key.data() + key.size(), index);
            if (decoded.ec != std::errc{} || decoded.ptr != key.data() + key.size() || index < 0)
                throw std::runtime_error("Invalid file index");
            const auto& name = entry.value().as_string();
            task.plan.renamedFiles.emplace(index, std::string(name.data(), name.size()));
        }
    }
    if (const auto trackers = data.if_contains("trackers")) {
        for (const auto& tracker : trackers->as_array()) {
            const auto& url = tracker.as_string();
            task.plan.trackers.emplace_back(url.data(), url.size());
        }
    }
    if (const auto resume = data.if_contains("resumeFile")) {
        const auto& name = resume->as_string();
        task.resumeFile.assign(name.data(), name.size());
        if (!task.resumeFile.empty() && !ManagedResume(id, task.resumeFile))
            throw std::runtime_error("Invalid resume filename");
    }
    return task;
}
}

struct TaskStore::Lock {
    HANDLE file{INVALID_HANDLE_VALUE};
    ~Lock() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
};

TaskStore::TaskStore(fs::path profile) : profile_(std::move(profile)), lock_(std::make_unique<Lock>())
{
    fs::create_directories(profile_);
    lock_->file = CreateFileW((profile_ / L"profile.lock").c_str(), GENERIC_WRITE, 0,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock_->file == INVALID_HANDLE_VALUE) throw std::runtime_error("Task profile in use");
    for (const auto* directory : {L"Tasks", L"Resume", L"Torrents"})
        fs::create_directories(profile_ / directory);
}

TaskStore::~TaskStore() = default;

fs::path TaskStore::Path(int id, const wchar_t* directory, const wchar_t* extension) const
{
    return profile_ / directory / (std::to_wstring(id) + extension);
}

std::vector<StoredTask> TaskStore::Load(int& failed)
{
    std::vector<int> ids;
    for (const auto& entry : fs::directory_iterator(profile_ / L"Tasks")) {
        const auto extension = entry.path().extension();
        const auto path = extension == L".bak" || extension == L".deleted" ? entry.path().stem() : entry.path();
        if (path.extension() != L".json") continue;
        const auto name = path.stem().u8string();
        int id{};
        const auto decoded = std::from_chars(name.data(), name.data() + name.size(), id);
        if (decoded.ec != std::errc{} || decoded.ptr != name.data() + name.size() || id < 1) continue;
        ids.push_back(id);
        lastId_ = std::max(lastId_, id);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::vector<StoredTask> tasks;
    for (const int id : ids) {
        if (fs::exists(Path(id, L"Tasks", L".json.deleted"))) continue;
        try { tasks.push_back(Decode(Path(id, L"Tasks", L".json"), id)); }
        catch (const std::exception&) {
            try { tasks.push_back(Decode(Path(id, L"Tasks", L".json.bak"), id)); }
            catch (const std::exception&) { ++failed; }
        }
    }
    return tasks;
}

void TaskStore::Remove(const StoredTask& task) const
{
    Write(Path(task.id, L"Tasks", L".json.deleted"), {}, false);
    std::error_code error;
    fs::remove(Path(task.id, L"Tasks", L".json"), error);
    fs::remove(Path(task.id, L"Tasks", L".json.bak"), error);
    fs::remove(Source(task), error);
    fs::remove(Path(task.id, L"Resume", L".resume"), error);
    const auto directory = profile_ / L"Resume";
    for (fs::directory_iterator files(directory, error), end; !error && files != end; files.increment(error)) {
        if (ManagedResume(task.id, files->path().filename().u8string())) {
            std::error_code ignored;
            fs::remove(files->path(), ignored);
        }
    }
}

std::vector<char> TaskStore::ReadDht() const
{
    return Read(profile_ / L"dht.state");
}

void TaskStore::SaveDht(const std::vector<char>& bytes) const
{
    Write(profile_ / L"dht.state", {bytes.data(), bytes.size()}, false);
}

int TaskStore::AllocateId()
{
    if (lastId_ == (std::numeric_limits<int>::max)()) throw std::runtime_error("Task IDs exhausted");
    return ++lastId_;
}

fs::path TaskStore::Source(const StoredTask& task) const
{
    return profile_ / L"Torrents" / (task.hash + ".torrent");
}

void TaskStore::SetMetadataDirectory(const fs::path& folder)
{
    metadataCopies_ = folder.is_absolute() ? folder : fs::path{};
}

void TaskStore::SaveSource(const StoredTask& task, const std::vector<char>& bytes) const
{
    if (!metadataCopies_.empty()) {
        fs::create_directories(metadataCopies_);
        const auto copy = metadataCopies_ / Source(task).filename();
        if (copy != Source(task)) Write(copy, {bytes.data(), bytes.size()}, false);
    }
    // Keep managed metadata with the profile so changing the copy folder cannot break restore.
    Write(Source(task), {bytes.data(), bytes.size()}, false);
}

void TaskStore::Save(const StoredTask& task) const
{
    json::array priorities, order;
    json::array trackers;
    json::object paths;
    for (int priority : task.plan.priorities) priorities.emplace_back(priority);
    for (int file : task.plan.order) order.emplace_back(file);
    for (const auto& [index, path] : task.plan.renamedFiles) paths[std::to_string(index)] = path;
    for (const auto& tracker : task.plan.trackers) trackers.emplace_back(tracker);
    const auto data = json::serialize(json::object{
        {"schemaVersion", 1}, {"infoHash", task.hash}, {"savePath", task.folder.u8string()},
        {"queueOrder", task.order}, {"running", task.running}, {"sequential", task.plan.sequential},
        {"taskDownloadKiB", task.plan.downloadKiB}, {"taskUploadKiB", task.plan.uploadKiB},
        {"filePriorities", std::move(priorities)}, {"fileOrder", std::move(order)},
        {"overrideTrackers", task.plan.overrideTrackers}, {"disableDht", task.plan.disableDht},
        {"disablePex", task.plan.disablePex}, {"superSeed", task.plan.superSeed},
        {"renamedFiles", std::move(paths)}, {"trackers", std::move(trackers)},
        {"resumeFile", task.resumeFile}
    });
    const auto path = Path(task.id, L"Tasks", L".json");
    bool keepBackup = false;
    try {
        Decode(path, task.id);
        keepBackup = true;
    } catch (const std::exception&) {
        // A corrupt primary must not replace an already usable backup.
    }
    Write(path, data, keepBackup);
}

std::vector<char> TaskStore::Resume(const StoredTask& task) const
{
    if (task.resumeFile.empty()) return Read(Path(task.id, L"Resume", L".resume"));
    return Read(profile_ / L"Resume" / fs::u8path(task.resumeFile));
}

void TaskStore::SaveResume(StoredTask& task, const std::vector<char>& bytes) const
{
    auto next = task;
    const auto filename = std::to_wstring(task.id) + L"." + Generation() + L".resume";
    next.resumeFile = fs::path(filename).u8string();
    const auto directory = profile_ / L"Resume";
    Write(directory / filename, {bytes.data(), bytes.size()}, false);
    // Publish the reference only after the new binary generation is durable.
    Save(next);
    task.resumeFile = std::move(next.resumeFile);
    std::string previous;
    try { previous = Decode(Path(task.id, L"Tasks", L".json.bak"), task.id).resumeFile; }
    catch (const std::exception&) {}
    std::error_code error;
    for (fs::directory_iterator files(directory, error), end; !error && files != end; files.increment(error)) {
        const auto name = files->path().filename().u8string();
        if (name != task.resumeFile && name != previous && ManagedResume(task.id, name)) {
            std::error_code ignored;
            fs::remove(files->path(), ignored);
        }
    }
}
