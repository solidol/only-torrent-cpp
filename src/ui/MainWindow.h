// +---------------------------------------------------------------+
// | EN  Declares the WTL main window and its message handlers.    |
// | UK  Оголошує головне вікно WTL та обробники його повідомлень. |
// +---------------------------------------------------------------+
#pragma once
#include <map>
#include <deque>
#include <future>
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlframe.h>
#include "FormLayout.h"
#include "DarkMenu.h"
#include "TransferProgress.h"
#include "PeerCountries.h"
#include "../engine/TorrentSession.h"

class MainWindow : public WTL::CFrameWindowImpl<MainWindow>, public WTL::CMessageFilter {
public:
    DECLARE_FRAME_WND_CLASS(L"OnlyTorrentCppMain", 100)
    ~MainWindow();
    BOOL PreTranslateMessage(MSG* message) override;
    void Show(int showCommand);
    void OpenArgument(const std::wstring& argument);
    static ULONG_PTR ProfileInstanceId();
    static bool ForwardArgument(const std::wstring& argument);

    BEGIN_MSG_MAP(MainWindow)
        MESSAGE_HANDLER(WM_CREATE, OnCreate)
        MESSAGE_HANDLER(WM_CLOSE, OnClose)
        MESSAGE_HANDLER(WM_SETTINGCHANGE, OnSettingsChanged)
        MESSAGE_HANDLER(WM_SIZE, OnSize)
        MESSAGE_HANDLER(WM_DESTROY, OnDestroyTray)
        MESSAGE_HANDLER(WM_APP + 20, OnTray)
        MESSAGE_HANDLER(WM_COPYDATA, OnShellCopy)
        MESSAGE_HANDLER(WM_APP + 21, OnShellOpen)
        MESSAGE_HANDLER(WM_NOTIFY, OnNotify)
        MESSAGE_HANDLER(WM_TIMER, OnTimer)
        MESSAGE_HANDLER(WM_COMMAND, OnCommand)
        MESSAGE_HANDLER(WM_GETMINMAXINFO, OnMinimumSize)
        MESSAGE_HANDLER(WM_DPICHANGED, OnDpiChanged)
        MESSAGE_HANDLER(WM_ERASEBKGND, OnErase)
        MESSAGE_RANGE_HANDLER(WM_CTLCOLORMSGBOX, WM_CTLCOLORSTATIC, OnControlColor)
        MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenu)
        MESSAGE_HANDLER(WM_MEASUREITEM, OnMeasureMenu)
        MESSAGE_HANDLER(WM_DRAWITEM, OnDrawMenu)
        MESSAGE_HANDLER(WM_NCPAINT, OnPaintChrome)
        MESSAGE_HANDLER(WM_MENUCHAR, OnMenuChar)
        CHAIN_MSG_MAP(WTL::CFrameWindowImpl<MainWindow>)
    END_MSG_MAP()

private:
    static constexpr UINT queueUp = 49001;
    static constexpr UINT queueDown = 49002;
    static constexpr UINT_PTR transferTimer = 1;

    HMENU BuildMenu(int parent, bool popup, std::vector<ACCEL>& accelerators);
    void OpenFileDialog();
    void OpenLinkDialog(const std::wstring& initial = {});
    void AddTorrent(const TorrentSource& source);
    void UpdateTransfers();
    void CheckForUpdate();
    void RefreshUpdateNotice();
    void ArrangeUpdateNotice();
    static constexpr UINT_PTR updateTimer = 2;
    HWND updateNotice_{};
    std::future<std::wstring> updateCheck_;
    void SetDark(bool value);
    void LoadAppearance();
    LRESULT OnSettingsChanged(UINT, WPARAM, LPARAM, BOOL&);
    bool systemTheme_{};
    bool progressBars_{true};
    void SampleSpeed(std::int64_t download, std::int64_t upload);
    static LRESULT CALLBACK DrawSpeed(HWND window, UINT message, WPARAM, LPARAM, UINT_PTR, DWORD_PTR data);
    std::deque<std::pair<std::int64_t, std::int64_t>> rates_;
    ULONGLONG lastSpeedSample_{};
    std::wstring visibleLog_;
    void UpdateEventLog(int task);
    void ScanWatchFolder();
    std::filesystem::path scannedFolder_;
    std::map<std::filesystem::path, std::filesystem::file_time_type> scannedFiles_;
    void UpdateTransferCommands();
    void UpdateTransferDetails();
    void UpdateTrackers(int task);
    void UpdatePeers(int task);
    PeerCountries peerCountries_;
    void UpdateFiles(int task);
    void ShowFileCommands(POINT point);
    void MoveSelectedTask(int direction);
    LRESULT DrawTransferList(NMLVCUSTOMDRAW& drawing);
    void SetSelectedRunning(bool running);
    int TaskAtRow(int row) const;
    std::vector<int> SelectedTasks() const;
    void RunTaskAction(std::wstring_view command);
    void OpenTaskFolder(int task);
    void FilterAndSort(std::vector<TorrentSnapshot>& tasks);
    bool confirmingClose_{};
    LRESULT OnClose(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnCreate(UINT, WPARAM, LPARAM, BOOL& handled);
    void SetTray(bool visible);
    void ActivateInstance();
    LRESULT OnTray(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnDestroyTray(UINT, WPARAM, LPARAM, BOOL&);
    bool trayVisible_{};
    LRESULT OnShellCopy(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnShellOpen(UINT, WPARAM, LPARAM, BOOL&);
    std::wstring pendingShellArgument_;
    LRESULT OnSize(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnNotify(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnTimer(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnCommand(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnMinimumSize(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnDpiChanged(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnErase(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnControlColor(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnContextMenu(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnMeasureMenu(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnDrawMenu(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnPaintChrome(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnMenuChar(UINT, WPARAM, LPARAM, BOOL& handled);

    FormLayout layout_{ReferenceForm(ReferenceWindow::Main)};
    TorrentSession transfers_;
    TransferProgress progress_;
    DarkMenu menuAppearance_;
    std::vector<TorrentSnapshot> snapshots_;
    HACCEL accelerators_{};
    HMENU contextMenu_{};
    bool dark_{};
    bool storageUnavailable_{};
    bool updatingRows_{};
    int category_{};
    int sortColumn_{-1};
    bool descending_{};
};
