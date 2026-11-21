// +---------------------------------------------------------------------+
// | EN  Declares selection of a local torrent file.                    |
// | UK  Оголошує вибір локального торрент-файлу.                       |
// +---------------------------------------------------------------------+
#pragma once
#include <windows.h>
#include <filesystem>
#include <optional>

std::optional<std::filesystem::path> OpenTorrent(HWND owner);
