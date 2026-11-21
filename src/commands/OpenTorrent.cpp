// +----------------------------------------------------------------+
// | EN  Opens the native Windows torrent file picker.               |
// | UK  Відкриває системне вікно вибору торрент-файлу Windows.      |
// +----------------------------------------------------------------+
#include "OpenTorrent.h"
#include <commdlg.h>
#include <stdexcept>

std::optional<std::filesystem::path> OpenTorrent(HWND owner)
{
    wchar_t path[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Торрент-файли (*.torrent)\0*.torrent\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = ARRAYSIZE(path);
    dialog.lpstrTitle = L"Відкрити торрент-файл";
    dialog.lpstrDefExt = L"torrent";
    dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
        OFN_NOCHANGEDIR | OFN_ENABLESIZING | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&dialog)) {
        if (CommDlgExtendedError() != 0)
            throw std::runtime_error("File dialog failed");
        return std::nullopt;
    }

    return std::filesystem::path(path);
}
