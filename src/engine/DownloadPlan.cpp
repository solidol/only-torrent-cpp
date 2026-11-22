// +---------------------------------------------------------------------+
// | EN  Validates relative file paths used by torrent download plans.  |
// | UK  Перевіряє відносні шляхи файлів у планах завантаження.          |
// +---------------------------------------------------------------------+
#include "DownloadPlan.h"
#include <algorithm>

bool SafeTorrentPath(const std::filesystem::path& path)
{
    if (path.empty() || path.has_root_path() || path.filename().empty()) return false;
    for (const auto& part : path) {
        const auto& name = part.native();
        if (name.empty() || name == L"." || name == L".." ||
            name.back() == L'.' || name.back() == L' ' ||
            name.find_first_of(L"<>:\"|?*") != std::wstring::npos ||
            std::any_of(name.begin(), name.end(), [](wchar_t ch) { return ch < L' '; })) return false;
        auto stem = name.substr(0, name.find(L'.'));
        while (!stem.empty() && stem.back() == L' ') stem.pop_back();
        if (_wcsicmp(stem.c_str(), L"CON") == 0 || _wcsicmp(stem.c_str(), L"PRN") == 0 ||
            _wcsicmp(stem.c_str(), L"AUX") == 0 || _wcsicmp(stem.c_str(), L"NUL") == 0 ||
            (stem.size() == 4 && stem.back() >= L'1' && stem.back() <= L'9' &&
                (_wcsnicmp(stem.c_str(), L"COM", 3) == 0 || _wcsnicmp(stem.c_str(), L"LPT", 3) == 0)))
            return false;
    }
    return true;
}
