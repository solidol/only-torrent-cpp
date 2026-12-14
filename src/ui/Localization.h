// +-------------------------------------------------------------------+
// | EN  Exposes translated interface text and the language setting.   |
// | UK  Надає перекладений текст інтерфейсу й налаштування мови.       |
// +-------------------------------------------------------------------+
#pragma once
#include <initializer_list>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

const wchar_t* FilePriorityText(int value);
std::wstring FormatSize(std::int64_t bytes);
void LoadLanguage();
std::filesystem::path ProfileDirectory();
std::string_view PreferredLanguage();
struct TransferLimits;
TransferLimits LoadTransferLimits();
struct FolderPreferences {
    std::filesystem::path downloads;
    std::filesystem::path watch;
    bool watchEnabled{};
    bool showDialog{true};
    bool start{true};
    bool systemTheme{};
    bool progressBars{true};
    std::filesystem::path metadataCopies;
};
FolderPreferences LoadFolderPreferences();
bool SavePreferences(std::string_view locale, TransferLimits limits, const FolderPreferences& folders);
const wchar_t* Tr(const wchar_t* key);
std::wstring TrFormat(const wchar_t* key, std::initializer_list<std::wstring_view> arguments);
