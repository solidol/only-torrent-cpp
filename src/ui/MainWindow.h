// +---------------------------------------------------------------+
// | EN  Declares the WTL main window and its message handlers.    |
// | UK  Оголошує головне вікно WTL та обробники його повідомлень. |
// +---------------------------------------------------------------+
#pragma once
#include <atlbase.h>
#include <atlapp.h>
#include <atlwin.h>
#include <atlframe.h>
#include "FormLayout.h"
#include "TransferProgress.h"
#include "../engine/TorrentSession.h"

class MainWindow : public WTL::CFrameWindowImpl<MainWindow>, public WTL::CMessageFilter {
public:
    DECLARE_FRAME_WND_CLASS(L"OnlyTorrentCppMain", 100)
    ~MainWindow();
    BOOL PreTranslateMessage(MSG* message) override;
    void Show(int showCommand);

    BEGIN_MSG_MAP(MainWindow)
        MESSAGE_HANDLER(WM_CREATE, OnCreate)
        MESSAGE_HANDLER(WM_SIZE, OnSize)
        MESSAGE_HANDLER(WM_NOTIFY, OnNotify)
        MESSAGE_HANDLER(WM_TIMER, OnTimer)
        MESSAGE_HANDLER(WM_COMMAND, OnCommand)
        MESSAGE_HANDLER(WM_GETMINMAXINFO, OnMinimumSize)
        MESSAGE_HANDLER(WM_DPICHANGED, OnDpiChanged)
        MESSAGE_HANDLER(WM_ERASEBKGND, OnErase)
        MESSAGE_RANGE_HANDLER(WM_CTLCOLORMSGBOX, WM_CTLCOLORSTATIC, OnControlColor)
        MESSAGE_HANDLER(WM_CONTEXTMENU, OnContextMenu)
        CHAIN_MSG_MAP(WTL::CFrameWindowImpl<MainWindow>)
    END_MSG_MAP()

private:
    static constexpr UINT queueUp = 49001;
    static constexpr UINT queueDown = 49002;
    static constexpr UINT_PTR transferTimer = 1;

    HMENU BuildMenu(int parent, bool popup, std::vector<ACCEL>& accelerators);
    void OpenFileDialog();
    void UpdateTransfers();
    void UpdateTransferCommands();
    void UpdateTransferDetails();
    void UpdateTrackers(int task);
    void UpdateFiles(int task);
    void ShowFileCommands(POINT point);
    void MoveSelectedTask(int direction);
    LRESULT DrawTransferList(NMLVCUSTOMDRAW& drawing);
    void SetSelectedRunning(bool running);
    LRESULT OnCreate(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnSize(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnNotify(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnTimer(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnCommand(UINT, WPARAM, LPARAM, BOOL& handled);
    LRESULT OnMinimumSize(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnDpiChanged(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnErase(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnControlColor(UINT, WPARAM, LPARAM, BOOL&);
    LRESULT OnContextMenu(UINT, WPARAM, LPARAM, BOOL& handled);

    FormLayout layout_{ReferenceForm(ReferenceWindow::Main)};
    TorrentSession transfers_;
    TransferProgress progress_;
    std::vector<TorrentSnapshot> snapshots_;
    HACCEL accelerators_{};
    HMENU contextMenu_{};
    bool dark_{};
    bool storageUnavailable_{};
};
