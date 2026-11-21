// +------------------------------------------------------------------------+
// | EN  Paints interpolated piece coverage and native progress percentages. |
// | UK  Малює інтерпольовану карту частин і системні смуги з відсотками.    |
// +------------------------------------------------------------------------+
#include "TransferProgress.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <string>
#include <uxtheme.h>
#include <vsstyle.h>

void TransferProgress::Attach(HWND fence)
{
    fence_ = fence;
    SetWindowSubclass(fence, FenceProcedure, 1, reinterpret_cast<DWORD_PTR>(this));
}

void TransferProgress::SetPieces(std::vector<std::uint8_t> pieces, bool dark)
{
    if (pieces == pieces_ && dark == dark_) return;
    pieces_ = std::move(pieces);
    dark_ = dark;
    InvalidateRect(fence_, nullptr, FALSE);
}

LRESULT CALLBACK TransferProgress::FenceProcedure(HWND fence, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    const auto self = reinterpret_cast<TransferProgress*>(data);
    if (message == WM_PAINT) {
        self->PaintFence(fence);
        return 0;
    }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_SIZE) InvalidateRect(fence, nullptr, FALSE);
    if (message == WM_NCDESTROY) {
        self->fence_ = nullptr;
        RemoveWindowSubclass(fence, FenceProcedure, id);
    }
    return DefSubclassProc(fence, message, wParam, lParam);
}

void TransferProgress::PaintFence(HWND fence) const
{
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(fence, &paint);
    RECT area{};
    GetClientRect(fence, &area);
    HBRUSH background = CreateSolidBrush(dark_ ? RGB(39, 39, 39) : GetSysColor(COLOR_WINDOW));
    FillRect(dc, &area, background);
    DeleteObject(background);

    if (!pieces_.empty() && area.right >= 3 && area.bottom >= 5) {
        const int pitch = std::max(2, MulDiv(3, GetDpiForWindow(fence), 96));
        const int stickCount = std::max(1, static_cast<int>(area.right) / pitch);
        const int stickWidth = pitch - 1;
        const int height = area.bottom - 4;
        const HBRUSH track = CreateSolidBrush(dark_ ? RGB(69, 69, 69) : RGB(222, 222, 222));
        const HBRUSH verified = CreateSolidBrush(dark_ ? RGB(86, 169, 255) : RGB(0, 102, 204));
        // Consecutive sticks cover equal intervals. Overlapping pieces contribute proportionally.
        const auto pieceCount = static_cast<double>(pieces_.size());
        for (int stick = 0; stick < stickCount; ++stick) {
            const double begin = pieceCount * stick / stickCount;
            const double end = pieceCount * (stick + 1) / stickCount;
            double complete = 0;
            for (auto piece = static_cast<std::size_t>(begin);
                 piece < pieces_.size() && piece < end; ++piece) {
                if (pieces_[piece])
                    complete += std::min(end, static_cast<double>(piece + 1)) -
                                std::max(begin, static_cast<double>(piece));
            }
            const int filled = static_cast<int>(std::lround(height * complete / (end - begin)));
            RECT bar{stick * pitch, 2, stick * pitch + stickWidth, area.bottom - 2};
            FillRect(dc, &bar, track);
            bar.top = bar.bottom - filled;
            FillRect(dc, &bar, verified);
        }
        DeleteObject(verified);
        DeleteObject(track);
    }
    EndPaint(fence, &paint);
}

void TransferProgress::DrawPercentage(HWND list, HDC dc, RECT cell, int progress, bool dark)
{
    InflateRect(&cell, -3, -2);
    if (cell.right <= cell.left || cell.bottom <= cell.top) return;
    progress = std::clamp(progress, 0, 1000000);
    RECT fill = cell;
    InflateRect(&fill, -2, -2);
    fill.right = fill.left + MulDiv(fill.right - fill.left, progress, 1000000);

    const int saved = SaveDC(dc);
    const auto theme = dark ? nullptr : OpenThemeData(list, L"PROGRESS");
    if (dark) {
        const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, RGB(39, 39, 39));
        FillRect(dc, &cell, brush);
        SetDCBrushColor(dc, RGB(79, 79, 79));
        FrameRect(dc, &cell, brush);
        SetDCBrushColor(dc, RGB(38, 96, 150));
        if (fill.right > fill.left) FillRect(dc, &fill, brush);
    } else if (theme) {
        DrawThemeBackground(theme, dc, PP_BAR, 0, &cell, nullptr);
        if (fill.right > fill.left)
            DrawThemeBackground(theme, dc, PP_FILL, PBFS_NORMAL, &fill, nullptr);
        CloseThemeData(theme);
    } else {
        FillRect(dc, &cell, GetSysColorBrush(COLOR_WINDOW));
        FrameRect(dc, &cell, GetSysColorBrush(COLOR_WINDOWFRAME));
        if (fill.right > fill.left) FillRect(dc, &fill, GetSysColorBrush(COLOR_HIGHLIGHT));
    }
    const auto label = std::to_wstring(progress / 10000) + L"%";
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, dark ? RGB(235, 235, 235) : GetSysColor(COLOR_WINDOWTEXT));
    DrawTextW(dc, label.c_str(), -1, &cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    RestoreDC(dc, saved);
}
