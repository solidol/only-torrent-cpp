// +----------------------------------------------------------------------+
// | EN  Hosts modal previews and handles dialog navigation.              |
// | UK  Створює модальні форми для перегляду й обробляє навігацію в них. |
// +----------------------------------------------------------------------+
#include "Localization.h"
#include "ReferenceDialog.h"
#include "TaskImportDialog.h"
#include "../engine/TorrentSession.h"
#include "TorrentFilePicker.h"
#include <memory>
#include <algorithm>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace {
struct DialogState {
    FormLayout layout;
    const std::wstring* torrentName{};
    std::int64_t size{};
    const std::vector<DownloadFile>* files{};
    std::unique_ptr<TorrentFilePicker> filePicker{};
    std::optional<TorrentDestination> destination{};
    TorrentSession* session{};
    TorrentSession* preferences{};
    std::unique_ptr<TaskImportDialog> importer{};
};

int ReadLimit(HWND control, int minimum, int maximum)
{
    wchar_t text[32]{};
    const int length = GetWindowTextLengthW(control);
    if (length < 1 || length >= static_cast<int>(ARRAYSIZE(text))) return -1;
    if (GetWindowTextW(control, text, ARRAYSIZE(text)) != length) return -1;
    int value = 0;
    for (int i = 0; i < length; ++i) {
        if (text[i] < L'0' || text[i] > L'9') return -1;
        value = value * 10 + (text[i] - L'0');
        if (value > maximum) return -1;
    }
    return value < minimum ? -1 : value;
}

void BrowseForFolder(HWND dialog, HWND edit)
{
    Microsoft::WRL::ComPtr<IFileOpenDialog> picker;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(picker.GetAddressOf())))) return;
    FILEOPENDIALOGOPTIONS options{};
    if (FAILED(picker->GetOptions(&options)) ||
        FAILED(picker->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST))) return;
    picker->SetTitle(Tr(L"ui.folder.title"));
    if (FAILED(picker->Show(dialog))) return;
    Microsoft::WRL::ComPtr<IShellItem> chosen;
    PWSTR path{};
    if (SUCCEEDED(picker->GetResult(chosen.GetAddressOf())) &&
        SUCCEEDED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        SetWindowTextW(edit, path);
        CoTaskMemFree(path);
    }
}

void CenterDialog(HWND dialog, FormLayout& layout)
{
    layout.SetDpi(GetDpiForWindow(dialog));
    const auto& form = layout.Definition();
    const auto size = layout.Scale({0, 0, form.width, form.height});
    RECT outer{0, 0, size.width, size.height};
    AdjustWindowRectExForDpi(&outer, GetWindowLongW(dialog, GWL_STYLE), FALSE,
        GetWindowLongW(dialog, GWL_EXSTYLE), GetDpiForWindow(dialog));
    HWND owner = GetWindow(dialog, GW_OWNER);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(owner ? owner : dialog, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT center = monitor.rcWork;
    if (owner) GetWindowRect(owner, &center);
    const int width = outer.right - outer.left, height = outer.bottom - outer.top;
    const int x = std::clamp((center.left + center.right - width) / 2, monitor.rcWork.left,
        std::max(monitor.rcWork.left, monitor.rcWork.right - width));
    const int y = std::clamp((center.top + center.bottom - height) / 2, monitor.rcWork.top,
        std::max(monitor.rcWork.top, monitor.rcWork.bottom - height));
    SetWindowPos(dialog, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

INT_PTR CALLBACK DialogProcedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG) {
        auto& state = *reinterpret_cast<DialogState*>(lParam);
        auto& layout = state.layout;
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        SetWindowTextW(dialog, Tr(layout.Definition().title));
        CenterDialog(dialog, layout);
        layout.Create(dialog);
        if (state.preferences) {
            const auto limits = LoadTransferLimits();
            SetWindowTextW(layout.Find(L"EditDownload"), std::to_wstring(limits.downloadKiB).c_str());
            SetWindowTextW(layout.Find(L"EditUpload"), std::to_wstring(limits.uploadKiB).c_str());
            SetWindowTextW(layout.Find(L"EditConnections"), std::to_wstring(limits.tasks).c_str());
        }
        if (state.session) state.importer = std::make_unique<TaskImportDialog>(dialog, layout, *state.session);
        if (state.torrentName) {
            SetWindowTextW(layout.Find(L"LabelName"), state.torrentName->c_str());
            const auto size = FormatSize(state.size);
            SetWindowTextW(layout.Find(L"LabelSize"), size.c_str());
            PWSTR path{};
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &path))) {
                SetWindowTextW(layout.Find(L"ComboBoxFolder"), path);
                CoTaskMemFree(path);
            }
            state.filePicker = std::make_unique<TorrentFilePicker>(layout, *state.files);
            for (const auto* name : {L"EditSubfolder", L"CheckBoxTaskLimits"})
                EnableWindow(layout.Find(name), FALSE);
        }
        return TRUE;
    }
    const auto state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!state) return FALSE;
    const auto layout = &state->layout;
    switch (message) {
    case WM_TIMER:
        if (state->importer && wParam == 1) {
            state->importer->Tick();
            return TRUE;
        }
        return FALSE;
    case WM_SIZE: layout->Arrange(); return TRUE;
    case WM_GETMINMAXINFO:
        layout->MinimumSize(*reinterpret_cast<MINMAXINFO*>(lParam));
        return TRUE;
    case WM_DPICHANGED: {
        layout->SetDpi(HIWORD(wParam));
        const auto& area = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(dialog, nullptr, area.left, area.top, area.right - area.left,
            area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return TRUE;
    }
    case WM_NOTIFY: {
        const auto& notification = *reinterpret_cast<const NMHDR*>(lParam);
        if (state->filePicker) state->filePicker->Notify(notification);
        if (state->importer) state->importer->Notify(notification);
        LRESULT result{};
        if (!layout->Notify(notification, result)) return FALSE;
        SetWindowLongPtrW(dialog, DWLP_MSGRESULT, result);
        return TRUE;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        const auto* node = layout->Command(id);
        if (state->importer && node && state->importer->Command(node->name, HIWORD(wParam))) return TRUE;
        if (state->filePicker && node && state->filePicker->Command(node->name, HIWORD(wParam)))
            return TRUE;
        const auto language = layout->Find(L"ComboBoxLanguage");
        if (state->preferences && (id == IDOK ||
            (node && (node->name == L"ButtonOk" || node->name == L"ButtonApply")))) {
            const TransferLimits limits{
                ReadLimit(layout->Find(L"EditDownload"), 0, TransferLimits::maxRateKiB),
                ReadLimit(layout->Find(L"EditUpload"), 0, TransferLimits::maxRateKiB),
                ReadLimit(layout->Find(L"EditConnections"), 1, TransferLimits::maxTasks)
            };
            if (limits.downloadKiB < 0 || limits.uploadKiB < 0 || limits.tasks < 0) {
                MessageBoxW(dialog, Tr(L"ui.limits.invalid"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                return TRUE;
            }
            const auto selection = SendMessageW(language, CB_GETCURSEL, 0, 0);
            const std::string_view locale = selection == 1 ? "en-US" : "uk-UA";
            const bool languageChanged = locale != PreferredLanguage();
            if (!SavePreferences(locale, limits)) {
                MessageBoxW(dialog, Tr(L"ui.limits.saveError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
                return TRUE;
            }
            state->preferences->SetLimits(limits);
            if (languageChanged)
                MessageBoxW(dialog, Tr(L"ui.language.restart"), Tr(L"form.FormMain.title"), MB_ICONINFORMATION);
            if (node && node->name == L"ButtonApply") return TRUE;
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (state->torrentName && (id == IDOK || (node && node->kind == Kind::Button))) {
            const HWND folder = layout->Find(L"ComboBoxFolder");
            const auto name = node ? node->name : std::wstring_view{};
            if (name == L"ButtonBrowse") {
                BrowseForFolder(dialog, folder);
                return TRUE;
            }
            if (id == IDOK || name == L"ButtonDownloadNow" || name == L"ButtonDownloadLater") {
                try {
                    std::wstring text(GetWindowTextLengthW(folder) + 1, L'\0');
                    text.resize(GetWindowTextW(folder, text.data(), static_cast<int>(text.size())));
                    std::filesystem::path path(text);
                    std::error_code error;
                    if (path.is_absolute() && std::filesystem::is_directory(path, error)) {
                        auto plan = state->filePicker->Plan();
                        if (std::none_of(plan.priorities.begin(), plan.priorities.end(),
                                [](int priority) { return priority > 0; })) {
                            MessageBoxW(dialog, Tr(L"ui.files.selectOne"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                            return TRUE;
                        }
                        state->destination = TorrentDestination{std::move(path), name != L"ButtonDownloadLater", std::move(plan)};
                        EndDialog(dialog, IDOK);
                        return TRUE;
                    }
                } catch (const std::exception&) {
                    // Let the user correct the folder without leaving the dialog.
                }
                MessageBoxW(dialog, Tr(L"ui.folder.invalid"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                return TRUE;
            }
        }
        if (id != IDCANCEL && (!node || node->kind != Kind::Button ||
            (node->name != L"ButtonCancel" && node->name != L"ButtonClose" && node->name != L"ButtonOk")))
            return FALSE;
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    case WM_CLOSE:
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORLISTBOX:
        return reinterpret_cast<INT_PTR>(layout->ControlColor(message,
            reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam)));
    }
    return FALSE;
}

void RunDialog(HWND owner, DialogState& state)
{
    // The trailing zero words denote no menu, default dialog class and an empty title.
    alignas(4) struct DialogTemplate {
        DLGTEMPLATE layout;
        WORD menu, windowClass, title;
    } definition{};
    definition.layout.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME |
        (state.layout.Definition().resizable ? WS_THICKFRAME : 0);
    definition.layout.dwExtendedStyle = WS_EX_CONTROLPARENT;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &definition.layout, owner,
        DialogProcedure, reinterpret_cast<LPARAM>(&state));
}
}

void ShowReferenceDialog(HWND owner, ReferenceWindow window, bool dark)
{
    DialogState state{FormLayout(ReferenceForm(window), dark)};
    RunDialog(owner, state);
}

void ShowPreferencesDialog(HWND owner, bool dark, TorrentSession& session)
{
    DialogState state{FormLayout(ReferenceForm(ReferenceWindow::Preferences), dark)};
    state.preferences = &session;
    RunDialog(owner, state);
}

void ShowTaskImportDialog(HWND owner, bool dark, TorrentSession& session)
{
    DialogState state{FormLayout(ReferenceForm(ReferenceWindow::ImportTasks), dark)};
    state.session = &session;
    RunDialog(owner, state);
}

std::optional<TorrentDestination> ChooseTorrentDestination(HWND owner, bool dark,
    const std::wstring& name, std::int64_t size, const std::vector<DownloadFile>& files)
{
    DialogState state{FormLayout(ReferenceForm(ReferenceWindow::AddTorrent), dark), &name, size, &files};
    RunDialog(owner, state);
    return std::move(state.destination);
}
