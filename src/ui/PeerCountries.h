// +------------------------------------------------------------+
// | EN  Looks up peer countries and owns their flag images.    |
// | UK  Визначає країни пірів і зберігає зображення прапорів.    |
// +------------------------------------------------------------+
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <cstddef>
#include <string>
#include <vector>

class PeerCountries {
public:
    PeerCountries() = default;
    ~PeerCountries();
    PeerCountries(const PeerCountries&) = delete;
    PeerCountries& operator=(const PeerCountries&) = delete;
    void Attach(HWND list);
    std::wstring Find(const unsigned char* address, std::size_t length) const;
    int Flag(const std::wstring& country) const;

private:
    bool loaded_{};
    HIMAGELIST images_{};
    std::vector<unsigned char> ranges_;
    std::vector<std::wstring> flags_;
    std::size_t ipv4Count_{}, ipv6Count_{};
};
