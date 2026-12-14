// +----------------------------------------------------------------------+
// | EN  Hosts modal previews and handles dialog navigation.              |
// | UK  Створює модальні форми для перегляду й обробляє навігацію в них. |
// +----------------------------------------------------------------------+
#include "Localization.h"
#include "../commands/ShellIntegration.h"
#include "ReferenceDialog.h"
#include <sstream>
#include <shellapi.h>
#include "TaskImportDialog.h"
#include "../commands/TorrentLink.h"
#include <chrono>
#include <future>
#include <thread>
#include "../engine/TorrentSession.h"
#include "../engine/TorrentSource.h"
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
    TorrentSession* linkSession{};
    std::wstring initialLink;
    std::future<std::vector<char>> request{};
    std::vector<char> metadata{};
    ULONGLONG linkDeadline{};
    bool magnet{};
    const TorrentDetails* details{};
    std::unique_ptr<TaskImportDialog> importer{};
};

void LinkError(DialogState& state)
{
    if (state.magnet) state.linkSession->CancelMagnet();
    state.magnet = false;
    state.linkDeadline = 0;
    EnableWindow(state.layout.Find(L"ButtonFetch"), TRUE);
    EnableWindow(state.layout.Find(L"EditLink"), TRUE);
    SetWindowTextW(state.layout.Find(L"LabelStatus"), Tr(L"ui.link.error"));
}

void BeginLink(DialogState& state)
{
    if (state.linkDeadline || state.request.valid()) return;
    const auto edit = state.layout.Find(L"EditLink");
    const int size = GetWindowTextLengthW(edit);
    if (size < 1 || size > 32767) { LinkError(state); return; }
    std::wstring link(size + 1, L'\0');
    link.resize(GetWindowTextW(edit, link.data(), static_cast<int>(link.size())));
    try {
        if (_wcsnicmp(link.c_str(), L"magnet:?", 8) == 0) {
            state.linkSession->StartMagnet(link);
            state.magnet = true;
        } else {
            std::promise<std::vector<char>> result;
            state.request = result.get_future();
            std::thread([link = std::move(link), result = std::move(result)]() mutable {
                try { result.set_value(DownloadTorrent(link)); }
                catch (...) { result.set_exception(std::current_exception()); }
            }).detach();
        }
        state.linkDeadline = GetTickCount64() + 65000;
        SetWindowTextW(state.layout.Find(L"LabelStatus"), Tr(L"ui.link.loading"));
        EnableWindow(state.layout.Find(L"ButtonFetch"), FALSE);
        EnableWindow(edit, FALSE);
    } catch (const std::exception&) { LinkError(state); }
}

void PollLink(HWND dialog, DialogState& state)
{
    if (!state.linkDeadline) return;
    try {
        if (state.magnet) state.metadata = state.linkSession->MagnetMetadata();
        else if (state.request.valid() && state.request.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            state.metadata = state.request.get();
            if (state.metadata.empty()) { LinkError(state); return; }
        }
        if (!state.metadata.empty()) { EndDialog(dialog, IDOK); return; }
        if (GetTickCount64() >= state.linkDeadline) {
            state.request = {};
            LinkError(state);
        }
    } catch (const std::exception&) { LinkError(state); }
}

std::wstring ControlText(HWND control)
{
    std::wstring value(GetWindowTextLengthW(control) + 1, L'\0');
    value.resize(GetWindowTextW(control, value.data(), static_cast<int>(value.size())));
    return value;
}

void ShowDiskSpace(FormLayout& layout)
{
    const auto folder = ControlText(layout.Find(L"ComboBoxFolder"));
    ULARGE_INTEGER available{};
    std::wstring text;
    if (!folder.empty() && GetDiskFreeSpaceExW(folder.c_str(), &available, nullptr, nullptr))
        text = TrFormat(L"ui.add.freeSpace", {FormatSize(static_cast<std::int64_t>(available.QuadPart))});
    SetWindowTextW(layout.Find(L"PaintBoxDisk"), text.c_str());
}

void ShowTorrentDetails(DialogState& state)
{
    auto& layout = state.layout;
    const auto& details = *state.details;
    SetWindowTextW(layout.Find(L"LabelPublisher"), details.publisher.c_str());
    SetWindowTextW(layout.Find(L"EditInfoHash"), details.hash.c_str());
    SetWindowTextW(layout.Find(L"MemoTrackers"), details.trackers.c_str());
    SetWindowTextW(layout.Find(L"MemoWebSeeds"), details.webSeeds.c_str());
    SetWindowTextW(layout.Find(L"MemoComment"), details.comment.c_str());
    for (const auto& item : {std::pair{L"LabelPublisherURL", &details.publisherUrl},
            std::pair{L"LabelCreator", &details.creator}, std::pair{L"LabelCreated", &details.created}}) {
        const auto label = layout.Find(item.first);
        const auto text = ControlText(label) + L" " + *item.second;
        SetWindowTextW(label, text.c_str());
    }
    ShowDiskSpace(layout);
}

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

bool Checked(HWND control)
{
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void Check(HWND control, bool checked)
{
    SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

std::string ProxyText(HWND edit)
{
    return std::filesystem::path(ControlText(edit)).u8string();
}

void UpdateProxyControls(FormLayout& layout)
{
    const auto type = SendMessageW(layout.Find(L"ComboBoxProxyType"), CB_GETCURSEL, 0, 0);
    for (const auto name : {L"EditProxyHost", L"EditProxyPort", L"EditProxyUser", L"EditProxyPassword"})
        EnableWindow(layout.Find(name), type > 0);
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
        if (state.linkSession) {
            SetWindowTextW(layout.Find(L"EditLink"), state.initialLink.c_str());
            SetTimer(dialog, 2, 150, nullptr);
        }
        if (state.preferences) {
            const auto limits = LoadTransferLimits();
            const auto folders = LoadFolderPreferences();
            SetWindowTextW(layout.Find(L"EditPort"), std::to_wstring(limits.port).c_str());
            SetWindowTextW(layout.Find(L"EditFolder"), folders.downloads.c_str());
            SetWindowTextW(layout.Find(L"EditWatchFolder"), folders.watch.c_str());
            Check(layout.Find(L"CheckBoxAutoStart"), AutoStartEnabled());
            Check(layout.Find(L"CheckBoxDHT"), limits.dht);
            Check(layout.Find(L"CheckBoxWatch"), folders.watchEnabled);
            Check(layout.Find(L"CheckBoxSystemTheme"), folders.systemTheme);
            Check(layout.Find(L"CheckBoxProgress"), folders.progressBars);
            SetWindowTextW(layout.Find(L"EditTorrentFolder"), folders.metadataCopies.c_str());
            Check(layout.Find(L"CheckBoxShowDialog"), folders.showDialog);
            Check(layout.Find(L"CheckBoxStart"), folders.start);
            SetWindowTextW(layout.Find(L"EditDownload"), std::to_wstring(limits.downloadKiB).c_str());
            SetWindowTextW(layout.Find(L"EditUpload"), std::to_wstring(limits.uploadKiB).c_str());
            SetWindowTextW(layout.Find(L"EditConnections"), std::to_wstring(limits.tasks).c_str());
            SetWindowTextW(layout.Find(L"EditActiveDownloads"), std::to_wstring(limits.downloads).c_str());
            const auto& proxy = limits.proxy;
            SendMessageW(layout.Find(L"ComboBoxProxyType"), CB_SETCURSEL, static_cast<int>(proxy.type), 0);
            SetWindowTextW(layout.Find(L"EditProxyHost"), std::filesystem::u8path(proxy.host).c_str());
            SetWindowTextW(layout.Find(L"EditProxyPort"), std::to_wstring(proxy.port).c_str());
            SetWindowTextW(layout.Find(L"EditProxyUser"), std::filesystem::u8path(proxy.username).c_str());
            SetWindowTextW(layout.Find(L"EditProxyPassword"), std::filesystem::u8path(proxy.password).c_str());
            for (const auto field : {L"EditProxyHost", L"EditProxyUser", L"EditProxyPassword"})
                SendMessageW(layout.Find(field), EM_SETLIMITTEXT, 255, 0);
            UpdateProxyControls(layout);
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
            const auto folders = LoadFolderPreferences();
            if (!folders.downloads.empty())
                SetWindowTextW(layout.Find(L"ComboBoxFolder"), folders.downloads.c_str());
            SendMessageW(dialog, DM_SETDEFID, GetDlgCtrlID(layout.Find(
                folders.start ? L"ButtonDownloadNow" : L"ButtonDownloadLater")), 0);
            state.filePicker = std::make_unique<TorrentFilePicker>(layout, *state.files);
            ShowTorrentDetails(state);
            SetWindowTextW(layout.Find(L"EditDownloadLimit"), L"0");
            SetWindowTextW(layout.Find(L"EditUploadLimit"), L"0");
            if (!state.files->empty()) {
                const auto first = std::filesystem::path(state.files->front().name);
                if (first.has_parent_path())
                    SetWindowTextW(layout.Find(L"EditSubfolder"), first.begin()->c_str());
                else {
                    SetWindowTextW(layout.Find(L"EditSubfolder"), first.stem().c_str());
                    ShowWindow(layout.Find(L"CheckBoxSingleFolder"), SW_SHOW);
                }
            }
        }
        return TRUE;
    }
    const auto state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!state) return FALSE;
    const auto layout = &state->layout;
    switch (message) {
    case WM_TIMER:
        if (state->linkSession && wParam == 2) { PollLink(dialog, *state); return TRUE; }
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
        if (state->linkSession && (id == IDOK || (node && node->name == L"ButtonFetch"))) {
            BeginLink(*state);
            return TRUE;
        }
        if (state->importer && node && state->importer->Command(node->name, HIWORD(wParam))) return TRUE;
        if (state->filePicker && node && state->filePicker->Command(node->name, HIWORD(wParam)))
            return TRUE;
        if (state->preferences && node) {
            if (node->name == L"ComboBoxProxyType" && HIWORD(wParam) == CBN_SELCHANGE) {
                UpdateProxyControls(*layout);
                return TRUE;
            }
            const auto edit = node->name == L"ButtonBrowse" ? L"EditFolder" :
                node->name == L"ButtonBrowseWatch" ? L"EditWatchFolder" :
                node->name == L"ButtonBrowseTorrents" ? L"EditTorrentFolder" : nullptr;
            if (edit) { BrowseForFolder(dialog, layout->Find(edit)); return TRUE; }
            if (node->name == L"ButtonRegisterAssociations") {
                if (!RegisterTorrentHandlers(Checked(layout->Find(L"CheckBoxAssociateTorrent")),
                        Checked(layout->Find(L"CheckBoxAssociateMagnet"))))
                    MessageBoxW(dialog, Tr(L"ui.shell.error"), Tr(L"form.FormMain.title"), MB_ICONERROR);
                return TRUE;
            }
            if (node->name == L"ButtonDefaultApps") {
                ShellExecuteW(dialog, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
                return TRUE;
            }
        }
        const auto language = layout->Find(L"ComboBoxLanguage");
        if (state->preferences && (id == IDOK ||
            (node && (node->name == L"ButtonOk" || node->name == L"ButtonApply")))) {
            TransferLimits limits{
                ReadLimit(layout->Find(L"EditDownload"), 0, TransferLimits::maxRateKiB),
                ReadLimit(layout->Find(L"EditUpload"), 0, TransferLimits::maxRateKiB),
                ReadLimit(layout->Find(L"EditConnections"), 1, TransferLimits::maxTasks),
                ReadLimit(layout->Find(L"EditPort"), 1, 65535), Checked(layout->Find(L"CheckBoxDHT")),
                ReadLimit(layout->Find(L"EditActiveDownloads"), 1, TransferLimits::maxTasks), {},
                LoadTransferLimits().bootstrap
            };
            if (limits.downloadKiB < 0 || limits.uploadKiB < 0 || limits.tasks < 0 || limits.port < 0) {
                MessageBoxW(dialog, Tr(L"ui.limits.invalid"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                return TRUE;
            }
            if (limits.downloads < 1 || limits.downloads > limits.tasks) {
                MessageBoxW(dialog, Tr(L"ui.queue.invalid"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                return TRUE;
            }
            const auto type = SendMessageW(layout->Find(L"ComboBoxProxyType"), CB_GETCURSEL, 0, 0);
            if (type > 0) {
                auto& proxy = limits.proxy;
                proxy.type = static_cast<ProxyType>(type);
                proxy.host = ProxyText(layout->Find(L"EditProxyHost"));
                proxy.port = ReadLimit(layout->Find(L"EditProxyPort"), 1, 65535);
                proxy.username = ProxyText(layout->Find(L"EditProxyUser"));
                proxy.password = ProxyText(layout->Find(L"EditProxyPassword"));
                if (proxy.host.empty() || proxy.host.find_first_of(" /\\@\t\r\n") != std::string::npos ||
                    proxy.port < 1 || (proxy.username.empty() && !proxy.password.empty()) ||
                    (proxy.type == ProxyType::Socks5 && (proxy.username.size() > 255 || proxy.password.size() > 255))) {
                    MessageBoxW(dialog, Tr(L"ui.proxy.invalid"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                    return TRUE;
                }
            }
            const auto selection = SendMessageW(language, CB_GETCURSEL, 0, 0);
            const std::string_view locale = selection == 1 ? "en-US" : "uk-UA";
            const bool languageChanged = locale != PreferredLanguage();
            const FolderPreferences folders{
                ControlText(layout->Find(L"EditFolder")), ControlText(layout->Find(L"EditWatchFolder")),
                Checked(layout->Find(L"CheckBoxWatch")), Checked(layout->Find(L"CheckBoxShowDialog")),
                Checked(layout->Find(L"CheckBoxStart")), Checked(layout->Find(L"CheckBoxSystemTheme")),
                Checked(layout->Find(L"CheckBoxProgress")), ControlText(layout->Find(L"EditTorrentFolder"))
            };
            if (!SavePreferences(locale, limits, folders)) {
                MessageBoxW(dialog, Tr(L"ui.limits.saveError"), Tr(L"form.FormMain.title"), MB_ICONERROR);
                return TRUE;
            }
            state->preferences->SetLimits(limits);
            state->preferences->SetMetadataDirectory(folders.metadataCopies);
            const bool launchOnLogin = Checked(layout->Find(L"CheckBoxAutoStart"));
            if (launchOnLogin != AutoStartEnabled() && !SetAutoStart(launchOnLogin)) {
                MessageBoxW(dialog, Tr(L"ui.shell.error"), Tr(L"form.FormMain.title"), MB_ICONERROR);
                return TRUE;
            }
            if (languageChanged)
                MessageBoxW(dialog, Tr(L"ui.language.restart"), Tr(L"form.FormMain.title"), MB_ICONINFORMATION);
            if (node && node->name == L"ButtonApply") return TRUE;
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (state->torrentName && node && node->name == L"ComboBoxFolder" &&
            (HIWORD(wParam) == CBN_EDITCHANGE || HIWORD(wParam) == CBN_SELCHANGE))
            ShowDiskSpace(*layout);
        if (state->torrentName && node && node->name == L"CheckBoxTaskLimits") {
            const BOOL enabled = SendMessageW(layout->Find(node->name), BM_GETCHECK, 0, 0) == BST_CHECKED;
            EnableWindow(layout->Find(L"EditDownloadLimit"), enabled);
            EnableWindow(layout->Find(L"EditUploadLimit"), enabled);
            return TRUE;
        }
        if (state->torrentName && (id == IDOK || (node && node->kind == Kind::Button))) {
            const HWND folder = layout->Find(L"ComboBoxFolder");
            const auto name = node ? node->name : std::wstring_view{};
            if (name == L"ButtonBrowse") {
                BrowseForFolder(dialog, folder);
                ShowDiskSpace(*layout);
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
                        plan.disableDht = !Checked(layout->Find(L"CheckBoxTaskDht"));
                        plan.disablePex = !Checked(layout->Find(L"CheckBoxTaskPex"));
                        plan.superSeed = Checked(layout->Find(L"CheckBoxSuperSeed"));
                        const auto trackers = ControlText(layout->Find(L"MemoTrackers"));
                        plan.overrideTrackers = trackers != state->details->trackers;
                        if (plan.overrideTrackers) {
                            std::wistringstream lines(trackers);
                            for (std::wstring line; std::getline(lines, line);) {
                                const auto first = line.find_first_not_of(L" \t\r");
                                if (first == std::wstring::npos) continue;
                                line = line.substr(first, line.find_last_not_of(L" \t\r") - first + 1);
                                if (line.compare(0, 7, L"http://") != 0 &&
                                    line.compare(0, 8, L"https://") != 0 && line.compare(0, 6, L"udp://") != 0) {
                                    MessageBoxW(dialog, Tr(L"ui.task.invalidTracker"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                                    return TRUE;
                                }
                                plan.trackers.push_back(std::filesystem::path(line).u8string());
                            }
                        }
                        if (SendMessageW(layout->Find(L"CheckBoxTaskLimits"), BM_GETCHECK, 0, 0) == BST_CHECKED) {
                            plan.downloadKiB = ReadLimit(layout->Find(L"EditDownloadLimit"), 0, TransferLimits::maxRateKiB);
                            plan.uploadKiB = ReadLimit(layout->Find(L"EditUploadLimit"), 0, TransferLimits::maxRateKiB);
                            if (plan.downloadKiB < 0 || plan.uploadKiB < 0) {
                                MessageBoxW(dialog, Tr(L"ui.limits.invalid"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                                return TRUE;
                            }
                        }
                        const auto subfolder = std::filesystem::path(ControlText(layout->Find(L"EditSubfolder")));
                        if (!subfolder.empty()) {
                            if (!SafeTorrentPath(subfolder) || subfolder.has_parent_path()) {
                                MessageBoxW(dialog, Tr(L"ui.add.subfolderError"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                                return TRUE;
                            }
                            const bool singleFolder = SendMessageW(layout->Find(L"CheckBoxSingleFolder"), BM_GETCHECK, 0, 0) == BST_CHECKED;
                            for (const auto& file : *state->files) {
                                const auto original = std::filesystem::path(file.name);
                                if (!original.has_parent_path() && !singleFolder) continue;
                                auto mapped = subfolder;
                                auto component = original.begin();
                                if (original.has_parent_path()) ++component;
                                for (; component != original.end(); ++component) mapped /= *component;
                                if (mapped != original) plan.renamedFiles[file.index] = mapped.u8string();
                            }
                        }
                        if (std::none_of(plan.priorities.begin(), plan.priorities.end(),
                                [](int priority) { return priority > 0; })) {
                            MessageBoxW(dialog, Tr(L"ui.files.selectOne"), Tr(L"form.FormMain.title"), MB_ICONWARNING);
                            return TRUE;
                        }
                        state->destination = TorrentDestination{std::move(path), (id == IDOK ? LoadFolderPreferences().start : name != L"ButtonDownloadLater"), std::move(plan)};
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

std::vector<char> RequestTorrentLink(HWND owner, bool dark, TorrentSession& session, const std::wstring& initial)
{
    DialogState state{FormLayout(ReferenceForm(ReferenceWindow::AddLink), dark)};
    state.linkSession = &session;
    state.initialLink = initial;
    RunDialog(owner, state);
    if (state.magnet) session.CancelMagnet();
    return std::move(state.metadata);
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
    const std::wstring& name, std::int64_t size, const std::vector<DownloadFile>& files, const TorrentDetails& details)
{
    DialogState state{FormLayout(ReferenceForm(ReferenceWindow::AddTorrent), dark), &name, size, &files};
    state.details = &details;
    RunDialog(owner, state);
    return std::move(state.destination);
}
