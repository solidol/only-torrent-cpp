// Dispatches manual updates and interrupted transaction recovery.
#include "Launch.h"
#include <windows.h>
#include <shellapi.h>
#include <filesystem>

namespace {
std::filesystem::path Installation()
{
    wchar_t path[32768]{};
    const auto size = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    return size && size < ARRAYSIZE(path) ? std::filesystem::path(path).parent_path() : std::filesystem::path{};
}
}

bool LaunchUpdater()
{
    const auto root = Installation();
    if (root.empty()) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", (root / L"otupdater.exe").c_str(),
        nullptr, root.c_str(), SW_SHOWNORMAL)) > 32;
}

bool PendingUpdate()
{
    std::error_code error;
    const auto root = Installation();
    return !root.empty() && std::filesystem::exists(root / L".ot-update/journal.json", error);
}
