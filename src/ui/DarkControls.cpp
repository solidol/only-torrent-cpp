// +-----------------------------------------------------------------------+
// | EN  Paints controls that retain light colors under native theming.   |
// | UK  Малює контроли, які лишаються світлими під нативною темою.       |
// +-----------------------------------------------------------------------+
#include "DarkControls.h"
#include <algorithm>
#include <commctrl.h>
#include <string>
#include <uxtheme.h>

namespace {
constexpr COLORREF surface = RGB(32, 32, 32);
constexpr COLORREF inset = RGB(39, 39, 39);
constexpr COLORREF raised = RGB(48, 48, 48);
constexpr COLORREF border = RGB(79, 79, 79);
constexpr COLORREF foreground = RGB(235, 235, 235);
constexpr COLORREF muted = RGB(163, 163, 163);
constexpr COLORREF accent = RGB(96, 168, 237);
constexpr UINT_PTR appearanceSubclass = 8;

enum class PaintKind { Header, Tabs, Status, Button, Group, Progress, Splitter, Combo };

void Fill(HDC dc, const RECT& rect, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void Frame(HDC dc, const RECT& rect, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

std::wstring Caption(HWND control)
{
    std::wstring text(GetWindowTextLengthW(control) + 1, L'\0');
    text.resize(GetWindowTextW(control, text.data(), static_cast<int>(text.size())));
    return text;
}

int Scale(HWND control, int value) { return MulDiv(value, GetDpiForWindow(control), 96); }

void Text(HDC dc, RECT rect, const wchar_t* text, UINT align, COLORREF color = foreground)
{
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text, -1, &rect, align | DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
}

void PaintHeader(HWND control, HDC dc, RECT area)
{
    Fill(dc, area, raised);
    for (int index = 0; index < Header_GetItemCount(control); ++index) {
        RECT cell{};
        wchar_t caption[512]{};
        HDITEMW item{};
        item.mask = HDI_TEXT | HDI_FORMAT;
        item.pszText = caption;
        item.cchTextMax = ARRAYSIZE(caption);
        if (!Header_GetItemRect(control, index, &cell) || !Header_GetItem(control, index, &item)) continue;
        Frame(dc, cell, border);
        InflateRect(&cell, -Scale(control, 6), 0);
        const UINT align = (item.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT :
            (item.fmt & HDF_JUSTIFYMASK) == HDF_CENTER ? DT_CENTER : DT_LEFT;
        Text(dc, cell, caption, align | DT_NOPREFIX);
    }
}

void PaintTabs(HWND control, HDC dc, RECT area)
{
    Fill(dc, area, surface);
    RECT page = area;
    TabCtrl_AdjustRect(control, FALSE, &page);
    InflateRect(&page, 2, 2);
    Frame(dc, page, border);
    const auto images = TabCtrl_GetImageList(control);
    for (int index = 0; index < TabCtrl_GetItemCount(control); ++index) {
        RECT cell{};
        wchar_t caption[512]{};
        TCITEMW item{};
        item.mask = TCIF_TEXT | TCIF_IMAGE;
        item.pszText = caption;
        item.cchTextMax = ARRAYSIZE(caption);
        item.iImage = -1;
        if (!TabCtrl_GetItemRect(control, index, &cell) || !TabCtrl_GetItem(control, index, &item)) continue;
        const bool selected = index == TabCtrl_GetCurSel(control);
        Fill(dc, cell, selected ? inset : raised);
        Frame(dc, cell, border);
        if (selected) Fill(dc, {cell.left, cell.top, cell.right, cell.top + Scale(control, 2)}, accent);
        cell.left += Scale(control, 5);
        if (images && item.iImage >= 0) {
            int width{}, height{};
            ImageList_GetIconSize(images, &width, &height);
            ImageList_Draw(images, item.iImage, dc, cell.left, (cell.top + cell.bottom - height) / 2, ILD_TRANSPARENT);
            cell.left += width + Scale(control, 4);
        }
        Text(dc, cell, caption, DT_LEFT | DT_NOPREFIX);
    }
}

void PaintStatus(HWND control, HDC dc, RECT area)
{
    Fill(dc, area, surface);
    Fill(dc, {area.left, area.top, area.right, area.top + 1}, border);
    const int parts = static_cast<int>(SendMessageW(control, SB_GETPARTS, 0, 0));
    for (int index = 0; index < parts; ++index) {
        RECT cell{};
        if (!SendMessageW(control, SB_GETRECT, index, reinterpret_cast<LPARAM>(&cell))) continue;
        const auto length = LOWORD(SendMessageW(control, SB_GETTEXTLENGTHW, index, 0));
        std::wstring caption(length + 1, L'\0');
        SendMessageW(control, SB_GETTEXTW, index, reinterpret_cast<LPARAM>(caption.data()));
        if (index) Fill(dc, {cell.left, cell.top, cell.left + 1, cell.bottom}, border);
        cell.left += Scale(control, 4);
        Text(dc, cell, caption.c_str(), DT_LEFT | DT_NOPREFIX);
    }
    if (GetWindowLongPtrW(control, GWL_STYLE) & SBARS_SIZEGRIP) {
        SetDCPenColor(dc, muted);
        SelectObject(dc, GetStockObject(DC_PEN));
        for (int offset = 4; offset <= 12; offset += 4) {
            const int gap = Scale(control, offset);
            MoveToEx(dc, area.right - gap, area.bottom - 2, nullptr);
            LineTo(dc, area.right - 2, area.bottom - gap);
        }
    }
}

void PaintButton(HWND control, HDC dc, RECT area)
{
    const auto style = GetWindowLongPtrW(control, GWL_STYLE) & BS_TYPEMASK;
    const auto state = SendMessageW(control, BM_GETSTATE, 0, 0);
    const auto checked = SendMessageW(control, BM_GETCHECK, 0, 0);
    const bool enabled = IsWindowEnabled(control);
    const bool pushed = (state & BST_PUSHED) != 0;
    const bool focused = GetFocus() == control;
    const bool check = style == BS_CHECKBOX || style == BS_AUTOCHECKBOX ||
        style == BS_3STATE || style == BS_AUTO3STATE;
    const bool radio = style == BS_RADIOBUTTON || style == BS_AUTORADIOBUTTON;
    const auto caption = Caption(control);
    if (check || radio) {
        Fill(dc, area, surface);
        const int size = Scale(control, 13);
        RECT mark{area.left + 1, (area.bottom - size) / 2, area.left + size + 1, (area.bottom + size) / 2};
        const auto fill = enabled && checked ? accent : raised;
        if (radio) {
            SetDCPenColor(dc, enabled ? muted : border);
            SetDCBrushColor(dc, fill);
            SelectObject(dc, GetStockObject(DC_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            Ellipse(dc, mark.left, mark.top, mark.right, mark.bottom);
            if (checked) {
                InflateRect(&mark, -3, -3);
                SetDCBrushColor(dc, surface);
                Ellipse(dc, mark.left, mark.top, mark.right, mark.bottom);
            }
        } else {
            Fill(dc, mark, fill);
            Frame(dc, mark, enabled ? muted : border);
            if (checked == BST_INDETERMINATE) {
                const auto middle = (mark.top + mark.bottom) / 2;
                Fill(dc, {mark.left + 3, middle - 1, mark.right - 3, middle + 1}, surface);
            } else if (checked) {
                SetDCPenColor(dc, enabled ? surface : muted);
                SelectObject(dc, GetStockObject(DC_PEN));
                MoveToEx(dc, mark.left + size / 4, mark.top + size / 2, nullptr);
                LineTo(dc, mark.left + size * 2 / 5, mark.top + size * 3 / 4);
                LineTo(dc, mark.left + size * 4 / 5, mark.top + size / 4);
            }
        }
        area.left += size + Scale(control, 5);
        Text(dc, area, caption.c_str(), DT_LEFT, enabled ? foreground : muted);
    } else {
        Fill(dc, area, pushed ? border : enabled ? raised : inset);
        Frame(dc, area, (focused || style == BS_DEFPUSHBUTTON) && enabled ? accent : border);
        InflateRect(&area, -Scale(control, 4), -2);
        Text(dc, area, caption.c_str(), DT_CENTER, enabled ? foreground : muted);
    }
    if (focused && enabled) {
        InflateRect(&area, -2, -2);
        DrawFocusRect(dc, &area);
    }
}

void PaintGroup(HWND control, HDC dc, RECT area)
{
    Fill(dc, area, surface);
    auto caption = Caption(control);
    SIZE size{};
    GetTextExtentPoint32W(dc, caption.data(), static_cast<int>(caption.size()), &size);
    auto outline = area;
    outline.top += size.cy / 2;
    Frame(dc, outline, border);
    const long margin = Scale(control, 7);
    RECT legend{margin, 0, std::min(area.right, margin + size.cx + 6), size.cy};
    Fill(dc, legend, surface);
    legend.left += 3;
    Text(dc, legend, caption.c_str(), DT_LEFT, IsWindowEnabled(control) ? foreground : muted);
}

void PaintProgress(HWND control, HDC dc, RECT area)
{
    Fill(dc, area, inset);
    Frame(dc, area, border);
    PBRANGE range{};
    SendMessageW(control, PBM_GETRANGE, 0, reinterpret_cast<LPARAM>(&range));
    const auto current = static_cast<int>(SendMessageW(control, PBM_GETPOS, 0, 0));
    if (range.iHigh <= range.iLow) return;
    InflateRect(&area, -1, -1);
    area.right = area.left + MulDiv(area.right - area.left, current - range.iLow, range.iHigh - range.iLow);
    Fill(dc, area, accent);
}

void PaintCombo(HWND control, HDC dc, RECT area)
{
    const bool enabled = IsWindowEnabled(control);
    Fill(dc, area, inset);
    COMBOBOXINFO info{sizeof(info)};
    GetComboBoxInfo(control, &info);
    const auto button = info.rcButton;
    Fill(dc, button, raised);
    Frame(dc, area, GetFocus() == control ? accent : border);
    if ((GetWindowLongPtrW(control, GWL_STYLE) & CBS_DROPDOWNLIST) == CBS_DROPDOWNLIST) {
        auto text = Caption(control);
        auto label = info.rcItem;
        label.left += Scale(control, 3);
        Text(dc, label, text.c_str(), DT_LEFT | DT_NOPREFIX, enabled ? foreground : muted);
    }
    const int x = (button.left + button.right) / 2;
    const int y = (button.top + button.bottom) / 2;
    const int radius = Scale(control, 3);
    SetDCPenColor(dc, enabled ? foreground : muted);
    SelectObject(dc, GetStockObject(DC_PEN));
    MoveToEx(dc, x - radius, y - 1, nullptr);
    LineTo(dc, x, y + radius - 1);
    LineTo(dc, x + radius + 1, y - 2);
}

void Paint(HWND control, HDC dc, PaintKind kind)
{
    const int saved = SaveDC(dc);
    const auto font = reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0));
    if (font) SelectObject(dc, font);
    RECT area{};
    GetClientRect(control, &area);
    switch (kind) {
    case PaintKind::Header: PaintHeader(control, dc, area); break;
    case PaintKind::Tabs: PaintTabs(control, dc, area); break;
    case PaintKind::Status: PaintStatus(control, dc, area); break;
    case PaintKind::Button: PaintButton(control, dc, area); break;
    case PaintKind::Group: PaintGroup(control, dc, area); break;
    case PaintKind::Progress: PaintProgress(control, dc, area); break;
    case PaintKind::Splitter: Fill(dc, area, border); break;
    case PaintKind::Combo: PaintCombo(control, dc, area); break;
    }
    RestoreDC(dc, saved);
}

LRESULT CALLBACK Procedure(HWND control, UINT message, WPARAM wParam, LPARAM lParam,
    UINT_PTR id, DWORD_PTR data)
{
    const auto kind = static_cast<PaintKind>(data);
    if (message == WM_PAINT || message == WM_PRINTCLIENT) {
        PAINTSTRUCT paint{};
        const HDC dc = message == WM_PAINT ? BeginPaint(control, &paint) : reinterpret_cast<HDC>(wParam);
        if (dc) Paint(control, dc, kind);
        if (message == WM_PAINT) EndPaint(control, &paint);
        return 0;
    }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_NCDESTROY) RemoveWindowSubclass(control, Procedure, id);
    const auto result = DefSubclassProc(control, message, wParam, lParam);
    if (message == WM_ENABLE || message == WM_SETFOCUS || message == WM_KILLFOCUS ||
        message == WM_SIZE || message == WM_SETTEXT || message == BM_SETCHECK || message == BM_SETSTATE ||
        message == TCM_SETCURSEL || message == CB_SETCURSEL || message == PBM_SETPOS ||
        message == SB_SETTEXTW || message == SB_SETPARTS)
        InvalidateRect(control, nullptr, FALSE);
    return result;
}

void Attach(HWND control, PaintKind kind, bool dark)
{
    if (dark) SetWindowSubclass(control, Procedure, appearanceSubclass, static_cast<DWORD_PTR>(kind));
    else RemoveWindowSubclass(control, Procedure, appearanceSubclass);
    InvalidateRect(control, nullptr, TRUE);
}
}

void ApplyDarkControl(HWND window, Kind kind, bool dark)
{
    switch (kind) {
    case Kind::TreeView:
    case Kind::ListView:
        if (kind == Kind::ListView)
            if (const auto header = ListView_GetHeader(window)) Attach(header, PaintKind::Header, dark);
        {
            const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
            const auto next = dark ? style & ~WS_EX_CLIENTEDGE : style | WS_EX_CLIENTEDGE;
            if (next != style) {
                SetWindowLongPtrW(window, GWL_EXSTYLE, next);
                SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED |
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        break;
    case Kind::PageControl: Attach(window, PaintKind::Tabs, dark); break;
    case Kind::StatusBar: Attach(window, PaintKind::Status, dark); break;
    case Kind::Button:
    case Kind::CheckBox: Attach(window, PaintKind::Button, dark); break;
    case Kind::RadioGroup:
        for (auto option = GetWindow(window, GW_CHILD); option; option = GetWindow(option, GW_HWNDNEXT))
            Attach(option, PaintKind::Button, dark);
        [[fallthrough]];
    case Kind::GroupBox: Attach(window, PaintKind::Group, dark); break;
    case Kind::ProgressBar: Attach(window, PaintKind::Progress, dark); break;
    case Kind::Splitter: Attach(window, PaintKind::Splitter, dark); break;
    case Kind::ComboBox:
        Attach(window, PaintKind::Combo, dark);
        [[fallthrough]];
    case Kind::Memo:
    case Kind::Edit: SetWindowTheme(window, dark ? L"DarkMode_Explorer" : nullptr, nullptr); break;
    default: break;
    }
}
