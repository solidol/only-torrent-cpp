// +-----------------------------------------------------------------+
// | EN  Loads the offline IP country index and the flag image strip. |
// | UK  Завантажує локальні діапазони IP і смугу прапорів країн.      |
// +-----------------------------------------------------------------+
#include "PeerCountries.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
constexpr std::size_t headerSize = 12;
constexpr int flagWidth = 24, flagHeight = 16;

std::size_t ReadCount(const unsigned char* bytes)
{
    return bytes[0] | (std::size_t(bytes[1]) << 8) | (std::size_t(bytes[2]) << 16) |
        (std::size_t(bytes[3]) << 24);
}

std::filesystem::path DataDirectory()
{
    wchar_t executable[32768];
    const auto length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
    if (!length || length == ARRAYSIZE(executable)) return {};
    return std::filesystem::path(std::wstring_view(executable, length)).parent_path() / L"peer-countries";
}
}

PeerCountries::~PeerCountries()
{
    if (images_) ImageList_Destroy(images_);
}

void PeerCountries::Attach(HWND list)
{
    if (loaded_) return;
    loaded_ = true;
    const auto directory = DataDirectory();
    if (directory.empty()) return;
    std::ifstream countryFile(directory / L"countries.bin", std::ios::binary | std::ios::ate);
    const auto length = countryFile.tellg();
    if (length >= static_cast<std::streamoff>(headerSize) && length <= 64 * 1024 * 1024) {
        ranges_.resize(static_cast<std::size_t>(length));
        countryFile.seekg(0);
        if (countryFile.read(reinterpret_cast<char*>(ranges_.data()), static_cast<std::streamsize>(length)) &&
            std::memcmp(ranges_.data(), "OTC1", 4) == 0) {
            const auto ipv4 = ReadCount(ranges_.data() + 4);
            const auto ipv6 = ReadCount(ranges_.data() + 8);
            const auto payload = ranges_.size() - headerSize;
            if (ipv4 <= payload / 10 && ipv6 <= (payload - ipv4 * 10) / 34 &&
                ipv4 * 10 + ipv6 * 34 == payload) {
                ipv4Count_ = ipv4;
                ipv6Count_ = ipv6;
            }
        }
    }
    std::wifstream flagCodes(directory / L"flags.txt");
    for (std::wstring code; flagCodes >> code;) flags_.push_back(code);
    if (flags_.empty() || flags_.size() > 676) return;
    const auto bitmap = static_cast<HBITMAP>(LoadImageW(nullptr, (directory / L"flags.bmp").c_str(),
        IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION));
    if (!bitmap) return;
    BITMAP shape{};
    if (GetObjectW(bitmap, sizeof(shape), &shape) && shape.bmWidth == flagWidth * static_cast<int>(flags_.size()) &&
        shape.bmHeight == flagHeight) {
        images_ = ImageList_Create(flagWidth, flagHeight, ILC_COLOR24 | ILC_MASK, static_cast<int>(flags_.size()), 0);
        if (images_ && ImageList_AddMasked(images_, bitmap, RGB(255, 0, 255)) >= 0)
            ListView_SetImageList(list, images_, LVSIL_SMALL);
    }
    DeleteObject(bitmap);
}

std::wstring PeerCountries::Find(const unsigned char* address, std::size_t length) const
{
    if (length != 4 && length != 16) return {};
    const auto count = length == 4 ? ipv4Count_ : ipv6Count_;
    const auto offset = headerSize + (length == 4 ? 0 : ipv4Count_ * 10);
    const auto stride = length * 2 + 2;
    std::size_t first = 0, last = count;
    while (first < last) {
        const auto middle = first + (last - first) / 2;
        const auto range = ranges_.data() + offset + middle * stride;
        if (std::memcmp(address, range, length) < 0) last = middle;
        else if (std::memcmp(address, range + length, length) > 0) first = middle + 1;
        else {
            const std::wstring code{wchar_t(range[length * 2]), wchar_t(range[length * 2 + 1])};
            return code == L"ZZ" ? std::wstring{} : code;
        }
    }
    return {};
}

int PeerCountries::Flag(const std::wstring& country) const
{
    if (!images_) return I_IMAGENONE;
    const auto found = std::lower_bound(flags_.begin(), flags_.end(), country);
    return found != flags_.end() && *found == country ? static_cast<int>(found - flags_.begin()) : I_IMAGENONE;
}
