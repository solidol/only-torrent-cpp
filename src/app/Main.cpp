// +------------------------------------------------------------------------------+
// | EN  Initializes native controls and runs the WTL message loop.               |
// | UK  Ініціалізує нативні елементи керування та запускає цикл повідомлень WTL. |
// +------------------------------------------------------------------------------+
#include "../ui/MainWindow.h"
#include "../ui/ReferenceDialog.h"
#include "../ui/Localization.h"
#include "../updater/Launch.h"
#include <shellapi.h>

#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

WTL::CAppModule _Module;

namespace {
struct InstanceLock {
    ATL::CHandle mutex;
    bool owned{};
    ~InstanceLock() { if (owned) ReleaseMutex(mutex); }
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int showCommand)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const INITCOMMONCONTROLSEX controls{
        sizeof(controls), ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES |
        ICC_TAB_CLASSES | ICC_PROGRESS_CLASS
    };
    if (!InitCommonControlsEx(&controls) || FAILED(_Module.Init(nullptr, instance)))
        return 1;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    LoadLanguage();

    std::wstring argument;
    int argumentCount{};
    if (auto argv = CommandLineToArgvW(GetCommandLineW(), &argumentCount)) {
        if (argumentCount == 2) argument = argv[1];
        LocalFree(argv);
    }
    const std::wstring_view preview(arguments);
    const bool isPreview = preview == L"--preview-uninstall" || preview == L"--preview-add-torrent";
    InstanceLock lock;
    const auto profileId = MainWindow::ProfileInstanceId();
    if (!isPreview && profileId) {
        const auto name = L"Local\\OnlyTorrentCppInstance-" + std::to_wstring(profileId);
        lock.mutex.Attach(CreateMutexW(nullptr, FALSE, name.c_str()));
        if (lock.mutex) {
            const auto deadline = GetTickCount64() + 10000;
            do {
                if (MainWindow::ForwardArgument(argument)) break;
                const DWORD wait = WaitForSingleObject(lock.mutex, 100);
                lock.owned = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
                if (lock.owned || wait == WAIT_FAILED) break;
            } while (GetTickCount64() < deadline);
        }
        if ((lock.mutex && !lock.owned) || MainWindow::ForwardArgument(argument)) {
            if (SUCCEEDED(com)) CoUninitialize();
            _Module.Term();
            return 0;
        }
    }
    if (preview != L"--updated" && PendingUpdate()) {
        if (SUCCEEDED(com)) CoUninitialize();
        _Module.Term();
        return LaunchUpdater() ? 0 : 1;
    }

    WTL::CMessageLoop loop;
    _Module.AddMessageLoop(&loop);
    MainWindow window;
    int result = 1;
    if (isPreview) {
        ShowReferenceDialog(nullptr, preview == L"--preview-uninstall" ?
            ReferenceWindow::Uninstall : ReferenceWindow::AddTorrent);
        result = 0;
    } else if (window.CreateEx(nullptr, nullptr, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN) != nullptr) {
        loop.AddMessageFilter(&window);
        window.Show(showCommand);
        window.OpenArgument(argument);
        result = loop.Run();
        loop.RemoveMessageFilter(&window);
    }
    _Module.RemoveMessageLoop();
    if (SUCCEEDED(com)) CoUninitialize();
    _Module.Term();
    return result;
}
