// +--------------------------------------------------------------------+
// | EN  Declares read-only imports from BitComet and µTorrent.         |
// | UK  Оголошує імпорт із BitComet і µTorrent у режимі читання.       |
// +--------------------------------------------------------------------+
#pragma once
#include "../engine/DownloadPlan.h"

enum class ImportSource { BitComet, UTorrent };

struct ImportedTask {
    std::wstring name;
    std::filesystem::path torrent, content, folder;
    std::string hash;
    DownloadPlan plan;
    const wchar_t* error{};
};

std::filesystem::path DefaultImportFile(ImportSource source);
std::vector<ImportedTask> ReadImportedTasks(ImportSource source, const std::filesystem::path& path);
