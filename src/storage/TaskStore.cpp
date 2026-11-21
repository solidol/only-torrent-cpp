// +---------------------------------------------------------------------+
// | EN  Writes task JSON, torrent copies and binary resume information. |
// | UK  Записує JSON задач, копії торрентів і бінарні дані відновлення. |
// +---------------------------------------------------------------------+
#include "TaskStore.h"
#include <windows.h>
#include <boost/json/src.hpp>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {
namespace fs = std::filesystem;
namespace json = boost::json;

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
    temporary += L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Create task file");
    DWORD written{};
    const bool success = bytes.size() <= MAXDWORD &&
        WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
        written == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    auto previous = path;
    previous += L".bak";
    const bool replaced = success && (backup && fs::exists(path) ?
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
    DecodeList(data, "filePriorities", task.plan.priorities);
    DecodeList(data, "fileOrder", task.plan.order);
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

std::vector<StoredTask> TaskStore::Load()
{
    std::vector<int> ids;
    for (const auto& entry : fs::directory_iterator(profile_ / L"Tasks")) {
        const auto path = entry.path().extension() == L".bak" ? entry.path().stem() : entry.path();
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
        try { tasks.push_back(Decode(Path(id, L"Tasks", L".json"), id)); }
        catch (const std::exception&) {
            try { tasks.push_back(Decode(Path(id, L"Tasks", L".json.bak"), id)); }
            catch (const std::exception&) { continue; }
        }
    }
    return tasks;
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

void TaskStore::SaveSource(const StoredTask& task, const std::vector<char>& bytes) const
{
    Write(Source(task), {bytes.data(), bytes.size()}, false);
}

void TaskStore::Save(const StoredTask& task) const
{
    json::array priorities, order;
    for (int priority : task.plan.priorities) priorities.emplace_back(priority);
    for (int file : task.plan.order) order.emplace_back(file);
    const auto data = json::serialize(json::object{
        {"schemaVersion", 1}, {"infoHash", task.hash}, {"savePath", task.folder.u8string()},
        {"queueOrder", task.order}, {"running", task.running}, {"sequential", task.plan.sequential},
        {"filePriorities", std::move(priorities)}, {"fileOrder", std::move(order)}
    });
    Write(Path(task.id, L"Tasks", L".json"), data, true);
}

std::vector<char> TaskStore::Resume(const StoredTask& task) const
{
    return Read(Path(task.id, L"Resume", L".resume"));
}

void TaskStore::SaveResume(const StoredTask& task, const std::vector<char>& bytes) const
{
    Write(Path(task.id, L"Resume", L".resume"), {bytes.data(), bytes.size()}, false);
}
