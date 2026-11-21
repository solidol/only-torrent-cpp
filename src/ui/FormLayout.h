// +-----------------------------------------------------------------------+
// | EN  Defines form descriptions and the native layout interface.        |
// | UK  Визначає описи форм та інтерфейс компонування нативних контролів. |
// +-----------------------------------------------------------------------+
#pragma once
#include <windows.h>
#include <commctrl.h>
#include "ReferenceForms.h"
#include <vector>

class FormLayout {
public:
    static constexpr int FirstControl = 1000;
    FormLayout(const Form& form, bool dark = false);
    ~FormLayout();
    FormLayout(const FormLayout&) = delete;
    FormLayout& operator=(const FormLayout&) = delete;

    void Create(HWND host);
    void Arrange();
    void SetDpi(UINT dpi);
    void SetDark(bool dark);
    void MoveSplitter(HWND splitter, POINT screenPoint);
    void SelectPage(HWND tabs, int page);
    bool Notify(const NMHDR& notification, LRESULT& result);
    HBRUSH ControlColor(UINT message, HDC dc, HWND control) const;
    void MinimumSize(MINMAXINFO& limits) const;
    HWND Find(std::wstring_view name) const;
    const Node* Command(int id) const;
    Bounds Scale(Bounds bounds) const;
    const Form& Definition() const;

private:
    HWND CreateControl(int index, HWND parent);
    void PopulateControl(int index);
    void ArrangeChildren(int parent, HWND window, int baseWidth, int baseHeight);
    void Place(int index, Bounds bounds, int baseWidth, int baseHeight);
    void ApplyAppearance();
    void LoadIcons();
    int Scale(int value) const;

    const Form& form_;
    HWND host_{};
    UINT dpi_{96};
    bool dark_{};
    HFONT font_{}, boldFont_{};
    HBRUSH surface_{}, paper_{};
    HIMAGELIST icons_{};
    int sidebarWidth_{182};
    int detailsHeight_{230};
    std::vector<HWND> controls_;
};
