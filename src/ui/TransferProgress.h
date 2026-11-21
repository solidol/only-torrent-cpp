// +-----------------------------------------------------------------------+
// | EN  Declares the piece fence and themed task-list progress rendering. |
// | UK  Оголошує «забір» частин і системний прогрес у списку задач.        |
// +-----------------------------------------------------------------------+
#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

class TransferProgress {
public:
    void Attach(HWND fence);
    void SetPieces(std::vector<std::uint8_t> pieces, bool dark);
    static void DrawPercentage(HWND list, HDC dc, RECT cell, int progress, bool dark);

private:
    static LRESULT CALLBACK FenceProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void PaintFence(HWND fence) const;

    HWND fence_{};
    std::vector<std::uint8_t> pieces_;
    bool dark_{};
};
