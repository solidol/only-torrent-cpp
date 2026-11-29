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

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int showCommand)
{
    if (std::wstring_view(arguments) != L"--updated" && PendingUpdate())
        return LaunchUpdater() ? 0 : 1;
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
    if (MainWindow::ForwardArgument(argument)) {
        if (SUCCEEDED(com)) CoUninitialize();
        _Module.Term();
        return 0;
    }

    WTL::CMessageLoop loop;
    _Module.AddMessageLoop(&loop);
    MainWindow window;
    int result = 1;
    const std::wstring_view preview(arguments);
    if (preview == L"--preview-uninstall" || preview == L"--preview-add-torrent") {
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
