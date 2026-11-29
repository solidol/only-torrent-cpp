// +-----------------------------------------------------+
// | EN  Downloads torrent metadata over HTTP and HTTPS. |
// | UK  Завантажує метадані торентів через HTTP і HTTPS. |
// +-----------------------------------------------------+
#include "TorrentLink.h"
#include <windows.h>
#include <winhttp.h>
#include <stdexcept>

namespace {
struct HttpHandle {
    HINTERNET value;
    ~HttpHandle() { if (value) WinHttpCloseHandle(value); }
};
}

std::vector<char> DownloadTorrent(const std::wstring& link)
{
    URL_COMPONENTS url{};
    url.dwStructSize = sizeof(url);
    url.dwHostNameLength = url.dwUrlPathLength = url.dwExtraInfoLength = url.dwUserNameLength = url.dwPasswordLength = DWORD(-1);
    if (!WinHttpCrackUrl(link.c_str(), 0, 0, &url) || !url.dwHostNameLength ||
        url.dwUserNameLength || url.dwPasswordLength ||
        (url.nScheme != INTERNET_SCHEME_HTTP && url.nScheme != INTERNET_SCHEME_HTTPS))
        throw std::runtime_error("Invalid HTTP torrent link");
    HttpHandle session{WinHttpOpen(L"Only Torrent", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value) throw std::runtime_error("WinHTTP initialization failed");
    WinHttpSetTimeouts(session.value, 10000, 10000, 10000, 10000);
    const std::wstring host(url.lpszHostName, url.dwHostNameLength);
    std::wstring path = url.dwUrlPathLength ? std::wstring(url.lpszUrlPath, url.dwUrlPathLength) : L"/";
    if (url.dwExtraInfoLength) path.append(url.lpszExtraInfo, url.dwExtraInfoLength);
    HttpHandle connection{WinHttpConnect(session.value, host.c_str(), url.nPort, 0)};
    if (!connection.value) throw std::runtime_error("WinHTTP connection failed");
    HttpHandle request{WinHttpOpenRequest(connection.value, L"GET", path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        url.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)};
    if (!request.value || !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request.value, nullptr))
        throw std::runtime_error("Torrent download failed");
    DWORD status{}, length = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX) || status != 200)
        throw std::runtime_error("Unexpected HTTP status");
    std::vector<char> result;
    char buffer[65536];
    const auto started = GetTickCount64();
    for (;;) {
        DWORD count{};
        if (!WinHttpReadData(request.value, buffer, sizeof(buffer), &count))
            throw std::runtime_error("Torrent download failed");
        if (!count) break;
        if (result.size() + count > 16 * 1024 * 1024 || GetTickCount64() - started > 60000)
            throw std::runtime_error("Torrent download limit exceeded");
        result.insert(result.end(), buffer, buffer + count);
    }
    return result;
}
