// +-------------------------------------------------------------+
// | EN  Checks for releases and lays out the toolbar notice.    |
// | UK  Перевіряє релізи й розміщує сповіщення на панелі.         |
// +-------------------------------------------------------------+
#include "MainWindow.h"
#include "ClientVersion.h"
#include "Localization.h"
#include "../commands/TorrentLink.h"
#include <boost/json.hpp>
#include <array>
#include <charconv>
#include <chrono>
#include <thread>

namespace {
using Version = std::array<unsigned, 4>;

bool ParseVersion(std::string_view value, Version& version)
{
    for (std::size_t index = 0; index < version.size(); ++index) {
        const auto delimiter = value.find('.');
        if ((delimiter == value.npos) != (index == version.size() - 1)) return false;
        const auto part = value.substr(0, delimiter);
        if (part.empty()) return false;
        const auto result = std::from_chars(part.data(), part.data() + part.size(), version[index]);
        if (result.ec != std::errc{} || result.ptr != part.data() + part.size()) return false;
        if (delimiter != value.npos) value.remove_prefix(delimiter + 1);
    }
    return true;
}

std::wstring NewVersion()
{
    namespace json = boost::json;
    const auto bytes = DownloadTorrent(L"https://api.github.com/repos/solidol/only-torrent-cpp/releases/latest");
    if (bytes.empty() || bytes.size() > 2 * 1024 * 1024) return {};
    const auto release = json::parse({bytes.data(), bytes.size()}).as_object();
    if (release.at("draft").as_bool() || release.at("prerelease").as_bool()) return {};
    const auto& tag = release.at("tag_name").as_string();
    if (tag.empty() || tag.front() != 'v') return {};
    const std::string version(tag.data() + 1, tag.size() - 1);
    Version local{}, remote{};
    if (!ParseVersion(version, remote) || !ParseVersion(OT_VERSION_TEXT, local) || remote <= local) return {};
    const auto package = "Only-Torrent-" + version + "-Win64.zip";
    bool hasZip = false, hasChecksum = false;
    for (const auto& asset : release.at("assets").as_array()) {
        const auto& name = asset.as_object().at("name").as_string();
        hasZip |= name == package;
        hasChecksum |= name == package + ".sha256";
    }
    return hasZip && hasChecksum ? std::wstring(version.begin(), version.end()) : std::wstring{};
}
}

void MainWindow::CheckForUpdate()
{
    if (updateCheck_.valid()) return;
    try {
        std::promise<std::wstring> result;
        updateCheck_ = result.get_future();
        std::thread([result = std::move(result)]() mutable {
            try { result.set_value(NewVersion()); }
            catch (...) { result.set_exception(std::current_exception()); }
        }).detach();
    } catch (...) {
        updateCheck_ = {};
    }
}

void MainWindow::RefreshUpdateNotice()
{
    if (!updateCheck_.valid() || updateCheck_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        const auto version = updateCheck_.get();
        const auto notice = version.empty() ? std::wstring{} : TrFormat(L"ui.update.available", {version});
        ::SetWindowTextW(updateNotice_, notice.c_str());
        ArrangeUpdateNotice();
    } catch (const std::exception&) {
        // A failed network check leaves the last successful result visible.
    }
}

void MainWindow::ArrangeUpdateNotice()
{
    if (!updateNotice_) return;
    const auto toolbar = layout_.Find(L"ToolBarMain");
    RECT area{}, lastButton{};
    ::GetClientRect(toolbar, &area);
    const auto count = ::SendMessageW(toolbar, TB_BUTTONCOUNT, 0, 0);
    if (count > 0) ::SendMessageW(toolbar, TB_GETITEMRECT, count - 1, reinterpret_cast<LPARAM>(&lastButton));
    const auto margin = MulDiv(10, GetDpiForWindow(m_hWnd), 96);
    const auto left = lastButton.right + margin;
    const auto width = area.right - left - margin;
    if (!::IsWindowVisible(toolbar) || width <= 0 || !::GetWindowTextLengthW(updateNotice_)) {
        ::ShowWindow(updateNotice_, SW_HIDE);
        return;
    }
    POINT origin{left, 0};
    ::MapWindowPoints(toolbar, m_hWnd, &origin, 1);
    ::SendMessageW(updateNotice_, WM_SETFONT, ::SendMessageW(toolbar, WM_GETFONT, 0, 0), FALSE);
    ::SetWindowPos(updateNotice_, HWND_TOP, origin.x, origin.y, width, area.bottom,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
