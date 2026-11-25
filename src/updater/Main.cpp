// Launches the standalone update interface without retaining an EXE lock.
#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    wchar_t module[32768]{};
    if (!GetModuleFileNameW(nullptr, module, ARRAYSIZE(module))) return 1;
    const auto root = std::filesystem::path(module).parent_path();
    wchar_t system[32768]{};
    if (!GetSystemDirectoryW(system, ARRAYSIZE(system))) return 1;
    const auto powershell = std::filesystem::path(system) / L"WindowsPowerShell/v1.0/powershell.exe";
    const auto quotedRoot = L"\"" + root.wstring() + L"\"";
    const auto probe = root / (L".ot-write-" + std::to_wstring(GetCurrentProcessId()));
    HANDLE writable = CreateFileW(probe.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    const bool elevate = writable == INVALID_HANDLE_VALUE;
    if (!elevate) CloseHandle(writable);
    const std::wstring arguments = L"-NoLogo -NoProfile -STA -ExecutionPolicy Bypass -File \"" +
        (root / L"otupdater.ps1").wstring() + L"\" -InstallRoot " + quotedRoot;
    SHELLEXECUTEINFOW launch{sizeof(launch)};
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    launch.lpVerb = elevate ? L"runas" : L"open";
    launch.lpFile = powershell.c_str();
    launch.lpParameters = arguments.c_str();
    launch.lpDirectory = root.c_str();
    launch.nShow = SW_HIDE;
    if (!ShellExecuteExW(&launch)) return 1;
    if (launch.hProcess) {
        AllowSetForegroundWindow(GetProcessId(launch.hProcess));
        CloseHandle(launch.hProcess);
    }
    return 0;
}
