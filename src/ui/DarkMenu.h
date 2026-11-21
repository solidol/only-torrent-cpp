// +-------------------------------------------------------------------+
// | EN  Styles the native menu while keeping Windows menu navigation. |
// | UK  Оформлює нативне меню зі збереженням навігації Windows.       |
// +-------------------------------------------------------------------+
#pragma once
#include <windows.h>
#include <list>
#include <string>

class DarkMenu {
public:
    ~DarkMenu();
    void Apply(HWND window, HMENU menu, HMENU context, bool dark);
    bool Measure(MEASUREITEMSTRUCT& item) const;
    bool Draw(const DRAWITEMSTRUCT& item) const;
    LRESULT Mnemonic(wchar_t key, HMENU menu) const;
    void PaintMenuBarGap() const;

private:
    struct Entry { std::wstring text; bool bar; };
    void ApplyTo(HMENU menu, bool bar, bool dark);
    std::list<Entry> entries_;
    HWND window_{};
    HBRUSH background_{};
};
