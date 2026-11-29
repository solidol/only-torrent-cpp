// +--------------------------------------------------------------+
// | EN  Declares the function that opens modal form previews.    |
// | UK  Оголошує функцію відкриття модальних форм для перегляду. |
// +--------------------------------------------------------------+
#pragma once
#include "FormLayout.h"
#include "../engine/DownloadPlan.h"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

void ShowReferenceDialog(HWND owner, ReferenceWindow window, bool dark = false);
class TorrentSession;
struct TorrentDetails;
std::vector<char> RequestTorrentLink(HWND owner, bool dark, TorrentSession& session, const std::wstring& initial);
void ShowPreferencesDialog(HWND owner, bool dark, TorrentSession& session);
void ShowTaskImportDialog(HWND owner, bool dark, TorrentSession& session);

struct TorrentDestination {
    std::filesystem::path folder;
    bool start;
    DownloadPlan plan;
};

std::optional<TorrentDestination> ChooseTorrentDestination(HWND owner, bool dark,
    const std::wstring& name, std::int64_t size, const std::vector<DownloadFile>& files, const TorrentDetails& details);
