// +--------------------------------------------------------------------------+
// | EN  Draws dark menu items, including accelerator and selection states.  |
// | UK  Малює темні пункти меню, гарячі клавіші та стани виділення.           |
// +--------------------------------------------------------------------------+
#include "DarkMenu.h"
#include <algorithm>
#include <vector>

namespace {
constexpr COLORREF backgroundColor = RGB(32, 32, 32);
constexpr COLORREF selectedColor = RGB(54, 62, 72);
constexpr COLORREF textColor = RGB(235, 235, 235);
constexpr COLORREF muted = RGB(152, 152, 152);

int Scale(HWND hwnd, int value) { return MulDiv(value, GetDpiForWindow(hwnd), 96); }

HFONT MenuFont(HWND window)
{
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0,
            GetDpiForWindow(window))) return nullptr;
    return CreateFontIndirectW(&metrics.lfMenuFont);
}

void Fill(HDC dc, const RECT& rect, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
}

DarkMenu::~DarkMenu() { if (background_) DeleteObject(background_); }

void DarkMenu::Apply(HWND window, HMENU menu, HMENU context, bool dark)
{
    window_ = window;
    if (dark && !background_) background_ = CreateSolidBrush(backgroundColor);
    ApplyTo(menu, true, dark);
    ApplyTo(context, false, dark);
    if (!dark) entries_.clear();
    DrawMenuBar(window);
}

void DarkMenu::ApplyTo(HMENU menu, bool bar, bool dark)
{
    if (!menu) return;
    MENUINFO info{sizeof(info)};
    info.fMask = MIM_BACKGROUND;
    info.hbrBack = dark ? background_ : nullptr;
    SetMenuInfo(menu, &info);
    for (int index = 0; index < GetMenuItemCount(menu); ++index) {
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_FTYPE | MIIM_SUBMENU | MIIM_DATA;
        if (!GetMenuItemInfoW(menu, index, TRUE, &item)) continue;
        if (item.hSubMenu) ApplyTo(item.hSubMenu, false, dark);
        if (dark && !(item.fType & MFT_OWNERDRAW)) {
            wchar_t text[512]{};
            GetMenuStringW(menu, index, text, ARRAYSIZE(text), MF_BYPOSITION);
            entries_.push_back({text, bar});
            item.dwItemData = reinterpret_cast<ULONG_PTR>(&entries_.back());
            item.fType |= MFT_OWNERDRAW;
        } else if (!dark && (item.fType & MFT_OWNERDRAW)) {
            item.fType &= ~MFT_OWNERDRAW;
            item.dwItemData = 0;
        } else continue;
        item.fMask = MIIM_FTYPE | MIIM_DATA;
        SetMenuItemInfoW(menu, index, TRUE, &item);
    }
}

bool DarkMenu::Measure(MEASUREITEMSTRUCT& item) const
{
    if (item.CtlType != ODT_MENU || !item.itemData) return false;
    const auto& entry = *reinterpret_cast<const Entry*>(item.itemData);
    if (entry.text.empty()) {
        item.itemWidth = 1;
        item.itemHeight = Scale(window_, 7);
        return true;
    }
    auto dc = GetDC(window_);
    HFONT font = MenuFont(window_);
    const auto previous = font ? SelectObject(dc, font) : nullptr;
    RECT size{};
    DrawTextW(dc, entry.text.c_str(), -1, &size, DT_CALCRECT | DT_SINGLELINE | DT_EXPANDTABS);
    if (previous) SelectObject(dc, previous);
    if (font) DeleteObject(font);
    ReleaseDC(window_, dc);
    item.itemWidth = size.right - size.left + Scale(window_, entry.bar ? 12 : 54);
    item.itemHeight = std::max<int>(size.bottom - size.top + Scale(window_, 4), Scale(window_, entry.bar ? 19 : 23));
    return true;
}

bool DarkMenu::Draw(const DRAWITEMSTRUCT& item) const
{
    if (item.CtlType != ODT_MENU || !item.itemData) return false;
    const auto& entry = *reinterpret_cast<const Entry*>(item.itemData);
    auto dc = item.hDC;
    const auto area = item.rcItem;
    const int saved = SaveDC(dc);
    HFONT font = MenuFont(window_);
    if (font) SelectObject(dc, font);
    Fill(dc, area, item.itemState & (ODS_SELECTED | ODS_HOTLIGHT) ? selectedColor : backgroundColor);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, item.itemState & (ODS_DISABLED | ODS_GRAYED) ? muted : textColor);
    if (entry.text.empty()) {
        const auto y = (area.top + area.bottom) / 2;
        Fill(dc, {area.left + 3, y, area.right - 3, y + 1}, RGB(75, 75, 75));
    } else {
        RECT label = area;
        label.left += Scale(window_, entry.bar ? 6 : 24);
        label.right -= Scale(window_, entry.bar ? 6 : 14);
        const auto tab = entry.text.find(L'\t');
        const UINT flags = DT_SINGLELINE | DT_VCENTER | (item.itemState & ODS_NOACCEL ? DT_HIDEPREFIX : 0);
        if (item.itemState & ODS_CHECKED) {
            RECT mark = area;
            mark.right = label.left;
            DrawTextW(dc, L"✓", 1, &mark, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        }
        DrawTextW(dc, entry.text.c_str(), static_cast<int>(std::min(tab, entry.text.size())), &label, flags);
        if (tab != std::wstring::npos)
            DrawTextW(dc, entry.text.c_str() + tab + 1, -1, &label, flags | DT_RIGHT);
    }
    RestoreDC(dc, saved);
    if (font) DeleteObject(font);
    return true;
}

LRESULT DarkMenu::Mnemonic(wchar_t key, HMENU menu) const
{
    int selected = -1;
    std::vector<int> matches;
    for (int index = 0; index < GetMenuItemCount(menu); ++index) {
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_DATA | MIIM_FTYPE | MIIM_STATE;
        if (!GetMenuItemInfoW(menu, index, TRUE, &item) || !item.dwItemData ||
            !(item.fType & MFT_OWNERDRAW)) continue;
        if (item.fState & MFS_HILITE) selected = index;
        if (item.fState & (MFS_DISABLED | MFS_GRAYED)) continue;
        const auto& text = reinterpret_cast<const Entry*>(item.dwItemData)->text;
        for (std::size_t pos = 0; pos + 1 < text.size() && text[pos] != L'\t'; ++pos) {
            if (text[pos] != L'&') continue;
            const auto letter = text[++pos];
            if (letter == L'&') continue;
            if (CompareStringOrdinal(&key, 1, &letter, 1, TRUE) == CSTR_EQUAL)
                matches.push_back(index);
            break;
        }
    }
    if (matches.empty()) return MAKELRESULT(0, MNC_IGNORE);
    if (matches.size() == 1) return MAKELRESULT(matches.front(), MNC_EXECUTE);
    const auto next = std::upper_bound(matches.begin(), matches.end(), selected);
    return MAKELRESULT(next == matches.end() ? matches.front() : *next, MNC_SELECT);
}

void DarkMenu::PaintMenuBarGap() const
{
    if (entries_.empty()) return;
    MENUBARINFO bar{sizeof(bar)}, item{sizeof(item)};
    const auto menu = GetMenu(window_);
    const auto count = GetMenuItemCount(menu);
    if (count < 1 || !GetMenuBarInfo(window_, OBJID_MENU, 0, &bar) ||
        !GetMenuBarInfo(window_, OBJID_MENU, count, &item)) return;
    RECT origin{};
    GetWindowRect(window_, &origin);
    RECT trailing{item.rcBar.right, bar.rcBar.top, bar.rcBar.right, bar.rcBar.bottom};
    OffsetRect(&trailing, -origin.left, -origin.top);
    if (trailing.right <= trailing.left) return;
    if (auto dc = GetWindowDC(window_)) {
        Fill(dc, trailing, backgroundColor);
        ReleaseDC(window_, dc);
    }
}
