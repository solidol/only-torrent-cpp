// +-----------------------------------------------------------------------+
// | EN  Reads and validates foreign torrent profiles without modifying them. |
// | UK  Читає й перевіряє профілі інших торрент-клієнтів без зміни даних.     |
// +-----------------------------------------------------------------------+
#include "TaskImport.h"
#include "../engine/TorrentSource.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <xmllite.h>
#include <libtorrent/bdecode.hpp>

namespace {
namespace fs = std::filesystem;
namespace lt = libtorrent;
using Microsoft::WRL::ComPtr;
constexpr auto maxSize = 64 * 1024 * 1024;

struct XmlNode {
    std::wstring name, text;
    std::vector<XmlNode> children;
    std::map<std::wstring, std::wstring> attributes;
};

void Check(HRESULT result)
{
    if (FAILED(result)) throw std::runtime_error("Invalid XML profile");
}

XmlNode ReadXml(const fs::path& path)
{
    ComPtr<IStream> stream;
    Check(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, 0,
        FALSE, nullptr, stream.GetAddressOf()));
    STATSTG stat{};
    Check(stream->Stat(&stat, STATFLAG_NONAME));
    if (stat.cbSize.QuadPart > maxSize) throw std::runtime_error("XML profile too large");
    ComPtr<IXmlReader> reader;
    Check(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(reader.GetAddressOf()), nullptr));
    Check(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
    Check(reader->SetProperty(XmlReaderProperty_MaxElementDepth, 64));
    Check(reader->SetInput(stream.Get()));
    XmlNode root;
    std::vector<XmlNode*> stack{&root};
    XmlNodeType type{};
    HRESULT result;
    unsigned count = 0;
    while ((result = reader->Read(&type)) == S_OK) {
        if (++count > 250000) throw std::runtime_error("XML profile node limit");
        const wchar_t* text{};
        UINT length{};
        if (type == XmlNodeType_Element) {
            Check(reader->GetLocalName(&text, &length));
            auto& node = stack.back()->children.emplace_back();
            node.name.assign(text, length);
            const bool empty = reader->IsEmptyElement();
            for (HRESULT attribute = reader->MoveToFirstAttribute(); attribute == S_OK;
                    attribute = reader->MoveToNextAttribute()) {
                Check(reader->GetLocalName(&text, &length));
                std::wstring name(text, length);
                Check(reader->GetValue(&text, &length));
                node.attributes.emplace(std::move(name), std::wstring(text, length));
            }
            reader->MoveToElement();
            if (!empty) stack.push_back(&node);
        } else if (type == XmlNodeType_EndElement) {
            stack.pop_back();
        } else if (type == XmlNodeType_Text || type == XmlNodeType_CDATA) {
            Check(reader->GetValue(&text, &length));
            stack.back()->text.append(text, length);
        }
    }
    Check(result);
    if (root.children.size() != 1 || stack.size() != 1) throw std::runtime_error("Invalid XML root");
    return std::move(root.children.front());
}

const XmlNode* Child(const XmlNode& parent, const wchar_t* name)
{
    for (const auto& node : parent.children)
        if (_wcsicmp(node.name.c_str(), name) == 0) return &node;
    return nullptr;
}

std::wstring Field(const XmlNode& node, const wchar_t* name)
{
    for (const auto& [attribute, value] : node.attributes)
        if (_wcsicmp(attribute.c_str(), name) == 0) return value;
    if (const auto* child = Child(node, name)) return child->text;
    return {};
}

fs::path TorrentPath(const fs::path& base, const fs::path& source, const fs::path& fallback)
{
    const auto path = source.is_absolute() ? source : base / source;
    if (!source.empty() && fs::is_regular_file(path)) return path;
    const auto leaf = (fallback.empty() ? source : fallback).filename();
    const auto cached = base / L"Torrents" / leaf;
    return fs::is_regular_file(cached) ? cached : base / leaf;
}

void AddTracker(DownloadPlan& plan, std::string url)
{
    if ((url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0 || url.rfind("udp://", 0) == 0) &&
        std::find(plan.trackers.begin(), plan.trackers.end(), url) == plan.trackers.end())
        plan.trackers.push_back(std::move(url));
}

std::int64_t Number(const std::wstring& text)
{
    std::size_t used{};
    const auto result = std::stoll(text, &used);
    if (used != text.size() || result < 0) throw std::runtime_error("Invalid file size or offset");
    return result;
}

std::string Hex(lt::string_view bytes)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (unsigned char byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

struct FileMapping {
    fs::path path;
    std::int64_t size{}, offset{};
};

void Prepare(ImportedTask& task, std::string_view hash, const std::vector<int>& priorities,
    const std::vector<FileMapping>* map)
{
    if (!fs::is_regular_file(task.torrent)) { task.error = L"ui.import.noTorrent"; return; }
    if (!task.content.is_absolute()) { task.error = L"ui.import.folder"; return; }
    const TorrentSource source(task.torrent);
    task.hash = source.InfoHash();
    if (task.name.empty()) task.name = source.Name();
    if (!hash.empty() && _stricmp(std::string(hash).c_str(), task.hash.c_str()) != 0) {
        task.error = L"ui.import.hash";
        return;
    }
    const auto files = source.Files();
    if (files.empty() || files.size() != priorities.size() || (map && files.size() != map->size())) {
        task.error = L"ui.import.mapping";
        return;
    }
    const bool multi = files.size() > 1 || fs::path(files.front().name).has_parent_path();
    task.folder = multi ? task.content : task.content.parent_path();
    if (!fs::is_directory(task.folder)) { task.error = L"ui.import.folder"; return; }
    std::set<std::wstring> names;
    bool any = false;
    for (std::size_t index = 0; index < files.size(); ++index) {
        const auto& file = files[index];
        if (map && ((*map)[index].size != file.size || (*map)[index].offset != file.offset)) {
            task.error = L"ui.import.mapping";
            return;
        }
        auto relative = task.content.filename();
        if (multi) {
            if (map) relative = (*map)[index].path;
            else {
                const fs::path torrentName(file.name);
                relative.clear();
                auto part = torrentName.begin();
                if (part != torrentName.end())
                    for (++part; part != torrentName.end(); ++part) relative /= *part;
            }
        }
        auto folded = fs::path(relative).make_preferred().wstring();
        if (!folded.empty()) CharLowerBuffW(folded.data(), static_cast<DWORD>(folded.size()));
        if (!SafeTorrentPath(relative) || !names.insert(std::move(folded)).second) {
            task.error = L"ui.import.mapping";
            return;
        }
        const auto full = task.folder / relative;
        if (!fs::exists(full) && (fs::exists(fs::path(full).concat(L".!ut")) ||
                                fs::exists(fs::path(full).concat(L".bc!")))) {
            task.error = L"ui.import.partial";
            return;
        }
        task.plan.priorities.resize(file.index + 1, 0);
        task.plan.priorities[file.index] = priorities[index];
        task.plan.renamedFiles[file.index] = relative.u8string();
        any |= priorities[index] > 0;
    }
    if (!any) task.error = L"ui.import.noSelection";
}

std::vector<ImportedTask> ReadBitComet(const fs::path& profile)
{
    const auto root = ReadXml(profile);
    const auto* torrents = Child(root, L"Torrents");
    if (_wcsicmp(root.name.c_str(), L"BitComet") != 0 || !torrents)
        throw std::runtime_error("Invalid BitComet profile");
    std::vector<ImportedTask> jobs;
    for (const auto& node : torrents->children) {
        if (_wcsicmp(node.name.c_str(), L"Torrent") != 0) continue;
        auto& task = jobs.emplace_back();
        task.name = Field(node, L"ShowName");
        if (task.name.empty()) task.name = Field(node, L"SaveName");
        try {
            task.torrent = TorrentPath(profile.parent_path(), Field(node, L"TorrentFile"), Field(node, L"Torrent"));
            task.content = Field(node, L"SaveLocation");
            if (task.content.empty()) task.content = fs::path(Field(node, L"SaveDirectory")) / Field(node, L"SaveName");
            if (!fs::is_regular_file(task.torrent)) { task.error = L"ui.import.noTorrent"; continue; }
            auto detail = task.torrent;
            detail.replace_extension(L".xml");
            const auto document = ReadXml(detail);
            const auto* list = Child(document, L"FileList");
            if (!list) { task.error = L"ui.import.mapping"; continue; }
            std::vector<int> priorities;
            std::vector<FileMapping> map;
            for (const auto& entry : list->children) {
                if (_wcsicmp(entry.name.c_str(), L"FileEntry") != 0) continue;
                if (_wcsicmp(Field(entry, L"WithBCExt").c_str(), L"true") == 0) { task.error = L"ui.import.partial"; break; }
                map.push_back({Field(entry, L"RelativePathName"), Number(Field(entry, L"Size")), Number(Field(entry, L"StartAt"))});
                priorities.push_back(Field(entry, L"Priority") == L"-1" ? 0 : 4);
            }
            if (task.error) continue;
            if (const auto* trackerList = Child(document, L"TrackerList"))
                for (const auto& tracker : trackerList->children) AddTracker(task.plan, fs::path(tracker.text).u8string());
            Prepare(task, fs::path(Field(node, L"InfoHashHex")).u8string(), priorities, &map);
        } catch (const std::exception&) { task.error = L"ui.import.mapping"; }
    }
    return jobs;
}

bool Populated(const lt::bdecode_node& node)
{
    if (node.type() == lt::bdecode_node::list_t) return node.list_size() != 0;
    if (node.type() == lt::bdecode_node::dict_t) return node.dict_size() != 0;
    if (node.type() == lt::bdecode_node::string_t) return !node.string_value().empty();
    return !!node;
}

std::vector<ImportedTask> ReadUTorrent(const fs::path& profile)
{
    std::ifstream input(profile, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > maxSize) throw std::runtime_error("Invalid resume.dat size");
    std::vector<char> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) throw std::runtime_error("Read resume.dat");
    const auto root = lt::bdecode(bytes, 64, 250000);
    if (root.type() != lt::bdecode_node::dict_t) throw std::runtime_error("Invalid resume.dat root");
    std::vector<ImportedTask> jobs;
    for (int index = 0; index < root.dict_size(); ++index) {
        const auto [key, record] = root.dict_at(index);
        const auto filename = fs::u8path(key.begin(), key.end());
        if (_wcsicmp(filename.extension().c_str(), L".torrent") != 0 ||
            record.type() != lt::bdecode_node::dict_t) continue;
        auto& task = jobs.emplace_back();
        task.name = filename.stem().wstring();
        try {
            const auto name = record.dict_find_string_value("caption");
            if (!name.empty()) task.name = fs::u8path(name.begin(), name.end()).wstring();
            task.torrent = TorrentPath(profile.parent_path(), filename, filename);
            const auto content = record.dict_find_string_value("path");
            task.content = fs::u8path(content.begin(), content.end());
            if (Populated(record.dict_find("mapped_files")) || Populated(record.dict_find("targets"))) {
                task.error = L"ui.import.renames";
                continue;
            }
            const auto trackerList = record.dict_find_list("trackers");
            if (trackerList)
                for (int item = 0; item < trackerList.list_size(); ++item) {
                    const auto tracker = trackerList.list_at(item);
                    if (tracker.type() == lt::bdecode_node::string_t) AddTracker(task.plan, tracker.string_value().to_string());
                }
            const auto selection = record.dict_find_string_value("prio");
            const auto hash = record.dict_find_string_value("info");
            std::vector<int> priorities;
            for (const auto value : selection) priorities.push_back(value == 0 ? 0 : 4);
            Prepare(task, hash.size() == 20 ? Hex(hash) : std::string{}, priorities, nullptr);
        } catch (const std::exception&) { task.error = L"ui.import.mapping"; }
    }
    return jobs;
}
}

fs::path DefaultImportFile(ImportSource source)
{
    PWSTR applicationData{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &applicationData))) return {};
    const fs::path base(applicationData);
    CoTaskMemFree(applicationData);
    return base / (source == ImportSource::BitComet ? L"BitComet/Downloads.xml" : L"uTorrent/resume.dat");
}

std::vector<ImportedTask> ReadImportedTasks(ImportSource source, const fs::path& path)
{
    return source == ImportSource::BitComet ? ReadBitComet(path) : ReadUTorrent(path);
}
