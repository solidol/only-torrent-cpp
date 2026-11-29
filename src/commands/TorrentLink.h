// +-----------------------------------------------------+
// | EN  Declares the HTTP(S) metadata downloader.       |
// | UK  Оголошує завантаження метаданих через HTTP(S).   |
// +-----------------------------------------------------+
#pragma once
#include <string>
#include <vector>
std::vector<char> DownloadTorrent(const std::wstring& link);
