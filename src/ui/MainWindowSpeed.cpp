// +-----------------------------------------------------+
// | EN  Draws the recent download and upload rates.    |
// | UK  Малює графік швидкостей приймання та віддачі.   |
// +-----------------------------------------------------+
#include "MainWindow.h"
#include "Localization.h"
#include <algorithm>

void MainWindow::SampleSpeed(std::int64_t download, std::int64_t upload)
{
    const auto now = GetTickCount64();
    if (now - lastSpeedSample_ < 950) return;
    lastSpeedSample_ = now;
    if (rates_.size() == 120) rates_.pop_front();
    rates_.emplace_back(download, upload);
    ::InvalidateRect(layout_.Find(L"PaintBoxSpeed"), nullptr, FALSE);
}

LRESULT CALLBACK MainWindow::DrawSpeed(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
    UINT_PTR, DWORD_PTR data)
{
    if (message != WM_PAINT) return DefSubclassProc(window, message, wParam, lParam);
    const auto& owner = *reinterpret_cast<const MainWindow*>(data);
    PAINTSTRUCT paint{};
    const auto dc = ::BeginPaint(window, &paint);
    RECT area{};
    ::GetClientRect(window, &area);
    SetDCBrushColor(dc, owner.dark_ ? RGB(32, 32, 32) : RGB(255, 255, 255));
    FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    std::int64_t peak = 1;
    for (const auto& [download, upload] : owner.rates_) peak = std::max({peak, download, upload});
    const auto legend = TrFormat(L"ui.speed.legend", {FormatSize(peak)});
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, owner.dark_ ? RGB(230, 230, 230) : RGB(25, 25, 25));
    TextOutW(dc, 8, 4, legend.c_str(), static_cast<int>(legend.size()));
    const auto previous = SelectObject(dc, GetStockObject(DC_PEN));
    for (const bool upload : {false, true}) {
        SetDCPenColor(dc, upload ? RGB(37, 163, 75) : RGB(0, 120, 215));
        std::size_t index = 120 - owner.rates_.size();
        MoveToEx(dc, static_cast<int>(index * area.right / 119), area.bottom - 1, nullptr);
        for (const auto& sample : owner.rates_) {
            const auto rate = upload ? sample.second : sample.first;
            LineTo(dc, static_cast<int>(index++ * area.right / 119),
                area.bottom - 1 - static_cast<int>(rate * std::max(0L, area.bottom - 25) / peak));
        }
    }
    SelectObject(dc, previous);
    ::EndPaint(window, &paint);
    return 0;
}
