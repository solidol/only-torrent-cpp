// +----------------------------------------------------------------------+
// | EN  Hosts modal previews and handles dialog navigation.              |
// | UK  Створює модальні форми для перегляду й обробляє навігацію в них. |
// +----------------------------------------------------------------------+
#include "Localization.h"
#include "ReferenceDialog.h"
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
    bool updatingSelection{};
    std::optional<TorrentDestination> destination{};
};

void PopulateTorrentFiles(FormLayout& layout, const std::vector<DownloadFile>& files)
{
    const HWND list = layout.Find(L"ListViewFiles");
    const HWND order = layout.Find(L"ListViewOrder");
    for (int row = 0; row < static_cast<int>(files.size()); ++row) {
        const auto& file = files[row];
        auto size = std::to_wstring(file.size);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.pszText = const_cast<wchar_t*>(file.name.c_str());
        if (ListView_InsertItem(list, &item) >= 0) {
            ListView_SetItemText(list, row, 1, size.data());
            ListView_SetCheckState(list, row, TRUE);
        }
        auto number = std::to_wstring(row + 1);
        item.pszText = number.data();
        if (ListView_InsertItem(order, &item) >= 0) {
            ListView_SetItemText(order, row, 1, const_cast<wchar_t*>(file.name.c_str()));
            ListView_SetItemText(order, row, 2, size.data());
            ListView_SetItemText(order, row, 3, const_cast<wchar_t*>(Tr(L"ui.files.normal")));
        }
    }
    SendMessageW(layout.Find(L"CheckBoxAll"), BM_SETCHECK, BST_CHECKED, 0);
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
        if (state.torrentName) {
            SetWindowTextW(layout.Find(L"LabelName"), state.torrentName->c_str());
            const auto size = TrFormat(L"ui.bytes", {std::to_wstring(state.size)});
            SetWindowTextW(layout.Find(L"LabelSize"), size.c_str());
            PWSTR path{};
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &path))) {
                SetWindowTextW(layout.Find(L"ComboBoxFolder"), path);
                CoTaskMemFree(path);
            }
            state.updatingSelection = true;
            PopulateTorrentFiles(layout, *state.files);
            state.updatingSelection = false;
            for (const auto* name : {L"EditSubfolder", L"EditSearch",
                 L"CheckBoxVideo", L"CheckBoxAudio", L"CheckBoxImages", L"CheckBoxOther",
                 L"CheckBoxTaskLimits"})
                EnableWindow(layout.Find(name), FALSE);
        }
        return TRUE;
    }
    const auto state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!state) return FALSE;
    const auto layout = &state->layout;
    switch (message) {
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
        if (state->files && !state->updatingSelection && notification.code == LVN_ITEMCHANGED &&
            notification.hwndFrom == layout->Find(L"ListViewFiles")) {
            const auto& change = reinterpret_cast<const NMLISTVIEW&>(notification);
            if ((change.uOldState ^ change.uNewState) & LVIS_STATEIMAGEMASK) {
                const HWND list = notification.hwndFrom;
                bool all = ListView_GetItemCount(list) != 0;
                for (int row = 0; all && row < ListView_GetItemCount(list); ++row)
                    all = ListView_GetCheckState(list, row) != 0;
                SendMessageW(layout->Find(L"CheckBoxAll"), BM_SETCHECK, all ? BST_CHECKED : BST_UNCHECKED, 0);
            }
        }
        LRESULT result{};
        if (!layout->Notify(notification, result)) return FALSE;
        SetWindowLongPtrW(dialog, DWLP_MSGRESULT, result);
        return TRUE;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        const auto* node = layout->Command(id);
        if (state->files && node && node->name == L"CheckBoxAll") {
            const HWND list = layout->Find(L"ListViewFiles");
            const auto checked = SendMessageW(layout->Find(L"CheckBoxAll"), BM_GETCHECK, 0, 0) == BST_CHECKED;
            state->updatingSelection = true;
            for (int row = 0; row < ListView_GetItemCount(list); ++row) ListView_SetCheckState(list, row, checked);
            state->updatingSelection = false;
            return TRUE;
        }
        const auto language = layout->Find(L"ComboBoxLanguage");
        if (language && node && (node->name == L"ButtonOk" || node->name == L"ButtonApply")) {
            const auto selection = SendMessageW(language, CB_GETCURSEL, 0, 0);
            const std::string_view locale = selection == 1 ? "en-US" : "uk-UA";
            if (locale != PreferredLanguage()) {
                const bool saved = SaveLanguage(locale);
                MessageBoxW(dialog, Tr(saved ? L"ui.language.restart" : L"ui.language.error"),
                    Tr(L"form.FormMain.title"), saved ? MB_ICONINFORMATION : MB_ICONERROR);
                if (!saved) return TRUE;
            }
            if (node->name == L"ButtonApply") return TRUE;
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
                        DownloadPlan plan;
                        const HWND files = layout->Find(L"ListViewFiles");
                        bool any = false;
                        for (int row = 0; row < static_cast<int>(state->files->size()); ++row) {
                            const auto index = (*state->files)[row].index;
                            plan.priorities.resize(index + 1, 0);
                            const auto selected = ListView_GetCheckState(files, row);
                            plan.priorities[index] = selected ? 4 : 0;
                            any = any || selected;
                        }
                        if (!any) {
                            MessageBoxW(dialog, Tr(L"ui.files.selectOne"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                            return TRUE;
                        }
                        plan.sequential = SendMessageW(layout->Find(L"CheckBoxSequential"), BM_GETCHECK, 0, 0) == BST_CHECKED;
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

std::optional<TorrentDestination> ChooseTorrentDestination(HWND owner, bool dark,
    const std::wstring& name, std::int64_t size, const std::vector<DownloadFile>& files)
{
    DialogState state{FormLayout(ReferenceForm(ReferenceWindow::AddTorrent), dark), &name, size, &files};
    RunDialog(owner, state);
    return std::move(state.destination);
}
