// +-------------------------------------------------------+
// | EN  Registers the client in the current user profile. |
// | UK  Реєструє клієнт у профілі поточного користувача.  |
// +-------------------------------------------------------+
#include "ShellIntegration.h"
#include <windows.h>
#include <shlobj.h>
#include <string>

namespace {
constexpr auto runKey = LR"(Software\Microsoft\Windows\CurrentVersion\Run)";
constexpr auto application = L"Only Torrent";
constexpr auto capabilities = LR"(Software\OnlyTorrentCpp\Capabilities)";

std::wstring Executable()
{
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length == ARRAYSIZE(path)) return {};
    return std::wstring(path, length);
}

bool SetValue(const wchar_t* key, const wchar_t* name, const std::wstring& value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_SZ, value.c_str(),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool RegisterHandler(const wchar_t* base, const wchar_t* group, const wchar_t* extension,
    const wchar_t* type, bool protocol, const std::wstring& command)
{
    const auto root = std::wstring(LR"(Software\Classes\)") + type;
    if (!SetValue(root.c_str(), nullptr, application) ||
        !SetValue((root + LR"(\shell\open\command)").c_str(), nullptr, command)) return false;
    if (protocol && !SetValue(root.c_str(), L"URL Protocol", L"")) return false;
    return SetValue((std::wstring(base) + group).c_str(), extension, type);
}
}

bool AutoStartEnabled()
{
    DWORD size{};
    return RegGetValueW(HKEY_CURRENT_USER, runKey, application, RRF_RT_REG_SZ,
        nullptr, nullptr, &size) == ERROR_SUCCESS;
}

bool SetAutoStart(bool enabled)
{
    if (!enabled) {
        const auto result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, application);
        return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
    }
    const auto executable = Executable();
    return !executable.empty() && SetValue(runKey, application, L"\"" + executable + L"\"");
}

bool RegisterTorrentHandlers(bool torrent, bool magnet)
{
    const auto executable = Executable();
    if (executable.empty() || (!torrent && !magnet)) return false;
    const auto command = L"\"" + executable + L"\" \"%1\"";
    if (!SetValue(capabilities, L"ApplicationName", application)) return false;
    if (torrent && !RegisterHandler(capabilities, LR"(\FileAssociations)", L".torrent",
            L"OnlyTorrentCpp.Torrent", false, command)) return false;
    if (magnet && !RegisterHandler(capabilities, LR"(\URLAssociations)", L"magnet",
            L"OnlyTorrentCpp.Magnet", true, command)) return false;
    if (!SetValue(LR"(Software\RegisteredApplications)", application, capabilities)) return false;
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}
