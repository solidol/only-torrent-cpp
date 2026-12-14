// +-------------------------------------------------------------------+
// | EN  Loads UTF-8 catalogs and saves the selected interface language. |
// | UK  Завантажує каталоги UTF-8 і зберігає вибрану мову інтерфейсу.    |
// +-------------------------------------------------------------------+
#include "Localization.h"
#include "../engine/TorrentSession.h"
#include <windows.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <boost/json.hpp>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>

namespace {
namespace json = boost::json;
namespace fs = std::filesystem;
std::map<std::wstring, std::wstring, std::less<>> catalog;
std::string language = "uk-UA";
fs::path settingsPath;

std::wstring ToWide(std::string_view text)
{
    const int size = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(count, L'\0');
    if (count) MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), count);
    return result;
}

std::string ProtectPassword(std::string_view password)
{
    if (password.empty()) return {};
    DATA_BLOB input{static_cast<DWORD>(password.size()),
        reinterpret_cast<BYTE*>(const_cast<char*>(password.data()))}, output{};
    if (!CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return {};
    DWORD count{};
    const DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    CryptBinaryToStringA(output.pbData, output.cbData, flags, nullptr, &count);
    std::string text(count, '\0');
    const bool converted = count && CryptBinaryToStringA(output.pbData, output.cbData, flags, text.data(), &count);
    LocalFree(output.pbData);
    if (!converted) return {};
    text.resize(count);
    return text;
}

bool ReadPassword(const std::string& encoded, std::string& password)
{
    if (encoded.empty()) return true;
    DWORD size{};
    if (!CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr))
        return false;
    std::vector<BYTE> bytes(size);
    if (!CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, bytes.data(), &size, nullptr, nullptr))
        return false;
    DATA_BLOB input{size, bytes.data()}, output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return false;
    password.assign(reinterpret_cast<const char*>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return true;
}

json::object ReadObject(const fs::path& path)
{
    if (path.empty()) return {};
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::string bytes{std::istreambuf_iterator<char>(file), {}};
    std::string_view data(bytes);
    if (data.substr(0, 3) == "\xef\xbb\xbf") data.remove_prefix(3);
    json::error_code error;
    auto value = json::parse(json::string_view(data.data(), data.size()), error);
    return !error && value.is_object() ? std::move(value.as_object()) : json::object{};
}

fs::path Profile()
{
    wchar_t overridePath[32768]{};
    const auto length = GetEnvironmentVariableW(L"OT_PROFILE_DIR", overridePath, ARRAYSIZE(overridePath));
    if (length && length < ARRAYSIZE(overridePath)) return fs::path(overridePath);
    PWSTR path{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &path))) return {};
    fs::path profile(path);
    CoTaskMemFree(path);
    return profile / L"Only Torrent Cpp";
}

bool MergeCatalog(const fs::path& path)
{
    auto entries = ReadObject(path);
    for (const auto& entry : entries) {
        if (!entry.value().is_string()) continue;
        const auto key = entry.key();
        const auto& text = entry.value().as_string();
        catalog.insert_or_assign(ToWide({key.data(), key.size()}), ToWide({text.data(), text.size()}));
    }
    return !entries.empty();
}
}

void LoadLanguage()
{
    const auto profile = ProfileDirectory();
    if (!profile.empty()) settingsPath = profile / L"settings.json";
    const auto settings = ReadObject(settingsPath);
    if (const auto* selected = settings.if_contains("interfaceLanguage"))
        if (selected->is_string() && selected->as_string() == "en-US") language = "en-US";

    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
    if (!length || length >= ARRAYSIZE(executable)) return;
    const auto directory = fs::path(executable).parent_path() / L"Languages";
    const bool englishAvailable = MergeCatalog(directory / L"en-US.json");
    if (language == "uk-UA" || !englishAvailable) {
        if (MergeCatalog(directory / L"uk-UA.json")) language = "uk-UA";
        else if (englishAvailable) language = "en-US";
    }
}

std::filesystem::path ProfileDirectory() { return Profile(); }

std::string_view PreferredLanguage() { return language; }

TransferLimits LoadTransferLimits()
{
    const auto settings = ReadObject(settingsPath);
    const auto number = [&](const char* key, int fallback, int minimum, int maximum) {
        const auto value = settings.if_contains(key);
        if (!value || !value->is_int64()) return fallback;
        const auto parsed = value->as_int64();
        return parsed >= minimum && parsed <= maximum ? static_cast<int>(parsed) : fallback;
    };
    const auto valueText = [&](const char* key) {
        const auto value = settings.if_contains(key);
        return value && value->is_string() ? std::string(value->as_string().data(), value->as_string().size()) :
            std::string{};
    };
    const int active = number("activeTaskLimit", 5, 1, TransferLimits::maxTasks);
    ProxySettings proxy{static_cast<ProxyType>(number("proxyType", 0, 0, 2)),
        valueText("proxyHost"), valueText("proxyUsername"), {}, number("proxyPort", 1080, 1, 65535)};
    // Leave the proxy selected on a different Windows account. Never silently go direct.
    ReadPassword(valueText("proxyPassword"), proxy.password);
    return {number("downloadLimitKiB", 0, 0, TransferLimits::maxRateKiB),
        number("uploadLimitKiB", 0, 0, TransferLimits::maxRateKiB),
        active, number("listenPort", 6881, 1, 65535), number("enableDht", 1, 0, 1) != 0,
        std::min(active, number("activeDownloadLimit", active, 1, TransferLimits::maxTasks)), std::move(proxy),
        settings.if_contains("dhtBootstrapNodes") ? valueText("dhtBootstrapNodes") : TransferLimits{}.bootstrap};
}

FolderPreferences LoadFolderPreferences()
{
    const auto settings = ReadObject(settingsPath);
    const auto path = [&](const char* key) {
        const auto value = settings.if_contains(key);
        if (!value || !value->is_string()) return fs::path{};
        const auto& text = value->as_string();
        return fs::u8path(text.begin(), text.end());
    };
    const auto flag = [&](const char* key, bool fallback) {
        const auto value = settings.if_contains(key);
        return value && value->is_bool() ? value->as_bool() : fallback;
    };
    return {path("downloadFolder"), path("watchFolder"), flag("watchEnabled", false),
        flag("showAddDialog", true), flag("startOnAdd", true),
        flag("systemTheme", false), flag("progressBars", true), path("torrentFolder")};
}

bool SavePreferences(std::string_view locale, TransferLimits limits, const FolderPreferences& folders)
{
    if (settingsPath.empty() || (locale != "uk-UA" && locale != "en-US")) return false;
    auto settings = ReadObject(settingsPath);
    if (!settings.if_contains("schemaVersion")) settings["schemaVersion"] = 1;
    settings["interfaceLanguage"] = json::string(json::string_view(locale.data(), locale.size()));
    settings["downloadLimitKiB"] = limits.downloadKiB;
    settings["uploadLimitKiB"] = limits.uploadKiB;
    settings["activeTaskLimit"] = limits.tasks;
    settings["activeDownloadLimit"] = limits.downloads;
    const auto& proxy = limits.proxy;
    const auto protectedPassword = ProtectPassword(proxy.password);
    if (!proxy.password.empty() && protectedPassword.empty()) return false;
    settings["proxyType"] = static_cast<int>(proxy.type);
    settings["proxyHost"] = proxy.host;
    settings["proxyPort"] = proxy.port;
    settings["proxyUsername"] = proxy.username;
    settings["proxyPassword"] = protectedPassword;
    settings["listenPort"] = limits.port;
    settings["enableDht"] = limits.dht ? 1 : 0;
    const auto savePath = [&](const char* key, const fs::path& path) {
        const auto utf8 = path.u8string();
        settings[key] = json::string(json::string_view(
            reinterpret_cast<const char*>(utf8.data()), utf8.size()));
    };
    savePath("downloadFolder", folders.downloads);
    savePath("watchFolder", folders.watch);
    settings["watchEnabled"] = folders.watchEnabled;
    settings["showAddDialog"] = folders.showDialog;
    settings["startOnAdd"] = folders.start;
    settings["systemTheme"] = folders.systemTheme;
    settings["progressBars"] = folders.progressBars;
    savePath("torrentFolder", folders.metadataCopies);
    std::error_code error;
    fs::create_directories(settingsPath.parent_path(), error);
    if (error) return false;
    // Each writer uses a unique temporary name. Replace only after closing successfully.
    auto temporary = settingsPath;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output << json::serialize(settings) << '\n';
    output.close();
    if (output && MoveFileExW(temporary.c_str(), settingsPath.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        language.assign(locale);
        return true;
    }
    fs::remove(temporary, error);
    return false;
}

const wchar_t* Tr(const wchar_t* key)
{
    const auto found = catalog.find(key);
    return found == catalog.end() ? key : found->second.c_str();
}

std::wstring TrFormat(const wchar_t* key, std::initializer_list<std::wstring_view> arguments)
{
    const std::wstring_view pattern(Tr(key));
    std::wstring text;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == L'{' && i + 2 < pattern.size() && pattern[i + 2] == L'}' &&
            pattern[i + 1] >= L'0' && pattern[i + 1] <= L'9') {
            const auto index = static_cast<std::size_t>(pattern[i + 1] - L'0');
            if (index < arguments.size()) {
                text += arguments.begin()[index];
                i += 2;
                continue;
            }
        }
        text += pattern[i];
    }
    return text;
}

const wchar_t* FilePriorityText(int value)
{
    if (value == 0) return Tr(L"ui.files.skip");
    if (value == 1) return Tr(L"ui.files.veryLow");
    if (value < 4) return Tr(L"ui.files.low");
    if (value == 4) return Tr(L"ui.files.normal");
    return Tr(value < 7 ? L"ui.files.high" : L"ui.files.highest");
}

std::wstring FormatSize(std::int64_t bytes)
{
    constexpr const wchar_t* units[]{L"B", L"KiB", L"MiB", L"GiB", L"TiB", L"PiB", L"EiB"};
    if (bytes < 0) return L"—";
    int unit = 0;
    double value = static_cast<double>(bytes);
    while (value >= 1024.0 && unit < 6) {
        value /= 1024.0;
        ++unit;
    }
    if (unit == 0) return std::to_wstring(bytes) + L" " + units[0];
    auto tenths = static_cast<std::int64_t>(value * 10 + 0.5);
    if (tenths == 10240 && unit < 6) {
        tenths = 10;
        ++unit;
    }
    auto text = std::to_wstring(tenths / 10);
    if (tenths % 10) {
        text += Tr(L"ui.size.decimal");
        text += std::to_wstring(tenths % 10);
    }
    return text + L" " + units[unit];
}
