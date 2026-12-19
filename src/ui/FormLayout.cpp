// +--------------------------------------------------------------------+
// | EN  Creates, arranges and styles controls from reference layouts.  |
// | UK  Створює, розміщує й оформлює контролі за описами форм еталона. |
// +--------------------------------------------------------------------+
#include "Localization.h"
#include "FormLayout.h"
#include "DarkControls.h"
#include "ClientVersion.h"
#include <algorithm>
#include <iterator>
#include <string>
#include <uxtheme.h>
#include <dwmapi.h>

namespace {
enum Flag {
    Enabled = 1, Visible = 2, ReadOnly = 4, Checked = 8, Default = 16, Cancel = 32,
    MultiSelect = 64, DropDownList = 128, Separator = 256, Borderless = 512,
    VerticalScroll = 1024, Bold = 2048, Numbers = 4096, HiddenTab = 8192
};
constexpr int FirstRadioOption = 100;

LRESULT CALLBACK DragSplitter(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                             UINT_PTR id, DWORD_PTR data)
{
    switch (message) {
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, id == 1 ? IDC_SIZEWE : IDC_SIZENS));
        return TRUE;
    case WM_LBUTTONDOWN:
        SetCapture(window);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == window) {
            POINT cursor{};
            GetCursorPos(&cursor);
            reinterpret_cast<FormLayout*>(data)->MoveSplitter(window, cursor);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == window) ReleaseCapture();
        return 0;
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, DragSplitter, id);
        break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

// Container controls forward notifications to the WTL frame or modal dialog.
LRESULT CALLBACK ForwardNotifications(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR id, DWORD_PTR host)
{
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(window, ForwardNotifications, id);
    if (message == WM_COMMAND || message == WM_NOTIFY || message == WM_CONTEXTMENU ||
        (message >= WM_CTLCOLORMSGBOX && message <= WM_CTLCOLORSTATIC))
        return SendMessageW(reinterpret_cast<HWND>(host), message, wParam, lParam);
    return DefSubclassProc(window, message, wParam, lParam);
}
}

const Form& FormLayout::Definition() const { return form_; }

FormLayout::FormLayout(const Form& form, bool dark)
    : form_(form), dark_(dark), controls_(form.count)
{
}

FormLayout::~FormLayout()
{
    if (font_) DeleteObject(font_);
    if (boldFont_) DeleteObject(boldFont_);
    if (surface_) DeleteObject(surface_);
    if (paper_) DeleteObject(paper_);
    if (icons_) ImageList_Destroy(icons_);
}

int FormLayout::Scale(int value) const { return MulDiv(value, dpi_, 96); }

Bounds FormLayout::Scale(Bounds bounds) const
{
    return {Scale(bounds.x), Scale(bounds.y), Scale(bounds.width), Scale(bounds.height)};
}

HWND FormLayout::Find(std::wstring_view name) const
{
    for (std::size_t i = 0; i < form_.count; ++i)
        if (form_.nodes[i].name == name)
            return controls_[i];
    return nullptr;
}

const Node* FormLayout::Command(int id) const
{
    const int index = id - FirstControl;
    return index >= 0 && static_cast<std::size_t>(index) < form_.count ? &form_.nodes[index] : nullptr;
}

void FormLayout::Create(HWND host)
{
    host_ = host;
    dpi_ = GetDpiForWindow(host_);
    for (int i = 0; i < static_cast<int>(form_.count); ++i) {
        const auto& node = form_.nodes[i];
        controls_[i] = CreateControl(i, node.parent < 0 ? host_ : controls_[node.parent]);
        if (controls_[i])
            PopulateControl(i);
    }
    ApplyAppearance();
    Arrange();
    for (int i = 0; i < static_cast<int>(form_.count); ++i)
        if (form_.nodes[i].kind == Kind::PageControl)
            SelectPage(controls_[i], 0);
}

HWND FormLayout::CreateControl(int index, HWND parent)
{
    const auto& node = form_.nodes[index];
    const wchar_t* type = WC_STATICW;
    const wchar_t* text = Tr(node.text);
    DWORD style = WS_CHILD | (node.flags & Visible ? WS_VISIBLE : 0);
    DWORD exStyle = 0;
    bool forwards = false;
    switch (node.kind) {
    case Kind::Panel:
    case Kind::TabSheet:
        text = L"";
        forwards = true;
        break;
    case Kind::Splitter: style |= SS_ETCHEDFRAME; break;
    case Kind::ToolBar:
        type = TOOLBARCLASSNAMEW;
        style |= TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_NOPARENTALIGN | CCS_NORESIZE | CCS_NODIVIDER;
        forwards = true;
        break;
    case Kind::StatusBar:
        type = STATUSCLASSNAMEW;
        style |= SBARS_SIZEGRIP | CCS_NOPARENTALIGN | CCS_NORESIZE;
        break;
    case Kind::TreeView:
        type = WC_TREEVIEWW;
        style |= TVS_SHOWSELALWAYS | WS_TABSTOP;
        if (node.name == L"TreeTorrentFiles")
            style |= TVS_CHECKBOXES | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT;
        exStyle = WS_EX_CLIENTEDGE;
        break;
    case Kind::PageControl:
        type = WC_TABCONTROLW;
        style |= WS_CLIPCHILDREN;
        if (node.name != L"PageControlSettings") style |= WS_TABSTOP;
        forwards = true;
        break;
    case Kind::GroupBox:
    case Kind::RadioGroup:
        type = WC_BUTTONW;
        style |= BS_GROUPBOX | WS_CLIPCHILDREN;
        forwards = true;
        break;
    case Kind::Button:
        type = WC_BUTTONW;
        style |= WS_TABSTOP | ((node.flags & Default) ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON);
        break;
    case Kind::CheckBox: type = WC_BUTTONW; style |= BS_AUTOCHECKBOX | WS_TABSTOP; break;
    case Kind::Edit:
    case Kind::Memo:
        type = WC_EDITW;
        style |= WS_TABSTOP | (node.kind == Kind::Memo ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL);
        if (node.flags & ReadOnly) style |= ES_READONLY;
        if (node.flags & VerticalScroll) style |= WS_VSCROLL;
        if (node.flags & Numbers) style |= ES_NUMBER;
        if (node.name == L"EditProxyPassword") style |= ES_PASSWORD;
        if (!(node.flags & Borderless)) exStyle = WS_EX_CLIENTEDGE;
        break;
    case Kind::ComboBox:
        type = WC_COMBOBOXW;
        style |= WS_TABSTOP | WS_VSCROLL | ((node.flags & DropDownList) ? CBS_DROPDOWNLIST : CBS_DROPDOWN);
        break;
    case Kind::ListView:
        type = WC_LISTVIEWW;
        style |= LVS_REPORT | LVS_SHOWSELALWAYS | WS_TABSTOP | LVS_SHAREIMAGELISTS;
        if (!(node.flags & MultiSelect)) style |= LVS_SINGLESEL;
        exStyle = WS_EX_CLIENTEDGE;
        break;
    case Kind::ProgressBar: type = PROGRESS_CLASSW; break;
    case Kind::PaintBox:
        if (node.name != L"PaintBoxBlocks") style |= SS_ETCHEDFRAME;
        break;
    case Kind::Label: style |= SS_NOPREFIX; break;
    default: return nullptr;
    }
    if (!(node.flags & Enabled)) style |= WS_DISABLED;
    if (forwards) exStyle |= WS_EX_CONTROLPARENT;
    HWND control = CreateWindowExW(exStyle, type, text, style, 0, 0, 0, 0, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(FirstControl + index)), GetModuleHandleW(nullptr), nullptr);
    if (control && forwards)
        SetWindowSubclass(control, ForwardNotifications, 1, reinterpret_cast<DWORD_PTR>(host_));
    if (control && node.kind == Kind::Splitter)
        SetWindowSubclass(control, DragSplitter, node.name == L"SplitterLeft" ? 1 : 2,
            reinterpret_cast<DWORD_PTR>(this));
    return control;
}

void FormLayout::PopulateControl(int index)
{
    const auto& node = form_.nodes[index];
    const HWND control = controls_[index];
    if (node.name == L"MemoAbout") {
        std::wstring description(Tr(node.text));
        constexpr std::wstring_view versionMarker = L"{version}";
        const auto position = description.find(versionMarker);
        if (position != std::wstring::npos) {
            description.replace(position, versionMarker.size(), OT_VERSION_WIDE);
            SetWindowTextW(control, description.c_str());
        }
    }
    if (node.flags & Checked && node.kind == Kind::CheckBox)
        SendMessageW(control, BM_SETCHECK, BST_CHECKED, 0);
    if (node.kind == Kind::Edit && *node.hint)
        SendMessageW(control, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(Tr(node.hint)));
    if (node.kind == Kind::ListView) {
        DWORD style = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER;
        if (node.name == L"ListViewTorrents" || node.name == L"ListViewPeers") style |= LVS_EX_SUBITEMIMAGES;
        if (node.name == L"ListViewFiles" && &form_ == &ReferenceForm(ReferenceWindow::AddTorrent))
            style |= LVS_EX_CHECKBOXES;
        ListView_SetExtendedListViewStyle(control, style);
        for (int i = 0; i < node.itemCount; ++i) {
            LVCOLUMNW column{LVCF_TEXT | LVCF_WIDTH | LVCF_FMT};
            const bool sizeColumn = (node.name == L"ListViewTorrents" && (i == 2 || (i >= 9 && i <= 11))) ||
                (node.name == L"ListViewFiles" && i == 1);
            column.fmt = sizeColumn ? LVCFMT_RIGHT : LVCFMT_LEFT;
            column.cx = Scale(node.items[i].width);
            column.pszText = const_cast<wchar_t*>(Tr(node.items[i].text));
            ListView_InsertColumn(control, i, &column);
        }
    } else if (node.kind == Kind::ComboBox) {
        for (int i = 0; i < node.itemCount; ++i)
            SendMessageW(control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Tr(node.items[i].text)));
        if (node.itemCount)
            SendMessageW(control, CB_SETCURSEL, node.name == L"ComboBoxLanguage" ?
                (PreferredLanguage() == "en-US" ? 1 : 0) : std::max(0, node.selection), 0);
    } else if (node.kind == Kind::RadioGroup) {
        for (int i = 0; i < node.itemCount; ++i) {
            HWND button = CreateWindowW(WC_BUTTONW, Tr(node.items[i].text),
                WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP | WS_TABSTOP : 0),
                0, 0, 0, 0, control, reinterpret_cast<HMENU>(static_cast<INT_PTR>(FirstRadioOption + i)),
                GetModuleHandleW(nullptr), nullptr);
            SendMessageW(button, BM_SETCHECK, i == node.selection ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    } else if (node.kind == Kind::PageControl) {
        for (int i = index + 1; i < static_cast<int>(form_.count); ++i) {
            const auto& tab = form_.nodes[i];
            if (tab.parent != index || tab.kind != Kind::TabSheet || (tab.flags & HiddenTab))
                continue;
            TCITEMW item{};
            item.mask = TCIF_TEXT | TCIF_PARAM | (tab.icon >= 0 ? TCIF_IMAGE : 0);
            item.pszText = const_cast<wchar_t*>(Tr(tab.text));
            item.iImage = tab.icon;
            item.lParam = i;
            TabCtrl_InsertItem(control, TabCtrl_GetItemCount(control), &item);
        }
    } else if (node.kind == Kind::ToolBar) {
        SendMessageW(control, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
        for (int i = index + 1; i < static_cast<int>(form_.count); ++i) {
            const auto& button = form_.nodes[i];
            if (button.parent != index || button.kind != Kind::ToolButton) continue;
            const bool separator = (button.flags & Separator) != 0;
            const bool available = button.name == L"ToolButtonAdd" ||
                button.name == L"ToolButtonTheme" || button.name == L"ToolButtonPreferences";
            TBBUTTON item{};
            item.iBitmap = separator ? Scale(button.bounds.width) : button.icon;
            item.idCommand = separator ? 0 : FirstControl + i;
            item.fsState = available ? TBSTATE_ENABLED : 0;
            item.fsStyle = separator ? BTNS_SEP :
                button.name == L"ToolButtonTheme" ? BTNS_CHECK : BTNS_BUTTON;
            SendMessageW(control, TB_ADDBUTTONSW, 1, reinterpret_cast<LPARAM>(&item));
        }
    } else if (node.kind == Kind::TreeView && node.name != L"TreeTorrentFiles") {
        const wchar_t* sidebar[]{L"ui.sidebar.all", L"ui.sidebar.downloading", L"ui.sidebar.completed",
            L"ui.sidebar.active", L"ui.sidebar.inactive", L"ui.sidebar.untagged"};
        const wchar_t* settings[]{L"form.FormPreferences.TabSheetInterface.text", L"form.FormPreferences.TabSheetFolders.text",
            L"form.FormPreferences.TabSheetConnection.text", L"form.FormPreferences.TabSheetBandwidth.text",
            L"form.FormPreferences.TabSheetFuture.text", L"form.FormPreferences.TabSheetAssociations.text"};
        constexpr int allTasks = 10, downloading = 11, completed = 12;
        constexpr int active = 2, inactive = 8, untagged = 5;
        const int image[]{allTasks, downloading, completed, active, inactive, untagged};
        const bool main = node.name == L"TreeViewSidebar";
        for (int i = 0; i < 6; ++i) {
            TVINSERTSTRUCTW item{};
            item.hParent = TVI_ROOT;
            item.hInsertAfter = TVI_LAST;
            item.item.mask = TVIF_TEXT | TVIF_PARAM | (main ? TVIF_IMAGE | TVIF_SELECTEDIMAGE : 0);
            auto text = main ? TrFormat(sidebar[i], {L"0"}) : std::wstring(Tr(settings[i]));
            item.item.pszText = text.data();
            item.item.lParam = i;
            item.item.iImage = item.item.iSelectedImage = image[i];
            TreeView_InsertItem(control, &item);
        }
        TreeView_SelectItem(control, TreeView_GetRoot(control));
    } else if (node.kind == Kind::StatusBar) {
        const auto zero = TrFormat(L"ui.rate", {L"0"});
        const auto down = TrFormat(L"ui.status.down", {zero});
        const auto up = TrFormat(L"ui.status.up", {zero});
        const wchar_t* text[]{Tr(L"ui.status.ready"), down.c_str(), up.c_str(), L"v" OT_VERSION_WIDE};
        int partWidths[]{Scale(560), Scale(780), Scale(1000), -1};
        SendMessageW(control, SB_SETPARTS, std::size(partWidths), reinterpret_cast<LPARAM>(partWidths));
        for (std::size_t i = 0; i < std::size(text); ++i)
            SendMessageW(control, SB_SETTEXTW, i, reinterpret_cast<LPARAM>(text[i]));
    }
}

void FormLayout::SelectPage(HWND tabs, int page)
{
    if (!tabs || page < 0 || page >= TabCtrl_GetItemCount(tabs)) return;
    TabCtrl_SetCurSel(tabs, page);
    const int tabsIndex = GetDlgCtrlID(tabs) - FirstControl;
    TCITEMW selected{};
    selected.mask = TCIF_PARAM;
    TabCtrl_GetItem(tabs, page, &selected);
    for (std::size_t i = 0; i < form_.count; ++i)
        if (form_.nodes[i].parent == tabsIndex && form_.nodes[i].kind == Kind::TabSheet)
            ShowWindow(controls_[i], i == static_cast<std::size_t>(selected.lParam) ? SW_SHOW : SW_HIDE);
}

bool FormLayout::Notify(const NMHDR& notification, LRESULT& result)
{
    if (notification.code == TCN_SELCHANGE) {
        SelectPage(notification.hwndFrom, TabCtrl_GetCurSel(notification.hwndFrom));
    } else if (notification.code == TVN_SELCHANGEDW && notification.hwndFrom == Find(L"TreeViewCategories")) {
        const auto& tree = reinterpret_cast<const NMTREEVIEWW&>(notification);
        SelectPage(Find(L"PageControlSettings"), static_cast<int>(tree.itemNew.lParam));
    } else if (notification.code == TTN_GETDISPINFOW) {
        auto& tip = reinterpret_cast<NMTTDISPINFOW&>(const_cast<NMHDR&>(notification));
        if (const auto* button = Command(static_cast<int>(notification.idFrom)))
            tip.lpszText = const_cast<wchar_t*>(Tr(*button->hint ? button->hint : button->text));
    } else {
        return false;
    }
    result = 0;
    return true;
}

void FormLayout::Arrange()
{
    if (host_) ArrangeChildren(-1, host_, form_.width, form_.height);
}

void FormLayout::MoveSplitter(HWND splitter, POINT screenPoint)
{
    const HWND parent = GetParent(splitter);
    ScreenToClient(parent, &screenPoint);
    RECT bounds{};
    GetClientRect(parent, &bounds);
    if (splitter == Find(L"SplitterLeft")) {
        const int rightEdge = MulDiv(bounds.right, 96, dpi_);
        sidebarWidth_ = std::clamp(MulDiv(screenPoint.x, 96, dpi_), 96, std::max(96, rightEdge - 320));
    } else {
        const int height = MulDiv(bounds.bottom, 96, dpi_);
        const int desired = MulDiv(bounds.bottom - screenPoint.y, 96, dpi_);
        detailsHeight_ = std::clamp(desired, 120, std::max(120, height - 125));
    }
    Arrange();
}

void FormLayout::ArrangeChildren(int parent, HWND window, int baseWidth, int baseHeight)
{
    RECT pixels{};
    GetClientRect(window, &pixels);
    const int width = MulDiv(pixels.right, 96, dpi_);
    const int height = MulDiv(pixels.bottom, 96, dpi_);
    Bounds available{0, 0, width, height};
    const auto isShown = [&](std::wstring_view name) {
        const HWND control = Find(name);
        return control && (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE);
    };
    const bool main = &form_ == &ReferenceForm(ReferenceWindow::Main);
    const bool mainRoot = main && parent == -1;
    const bool mainContent = main && parent >= 0 && form_.nodes[parent].name == L"PanelContent";
    const int toolbarHeight = isShown(L"ToolBarMain") ? 34 : 0;
    const int sidebarWidth = isShown(L"TreeViewSidebar") ? std::min(sidebarWidth_, std::max(96, width - 320)) : 0;
    const int detailsHeight = isShown(L"PageControlDetails") ? std::min(detailsHeight_, std::max(120, height - 125)) : 0;

    for (auto alignment : {Align::Top, Align::Bottom, Align::Left, Align::Client, Align::None}) {
        for (int i = 0; i < static_cast<int>(form_.count); ++i) {
            const auto& node = form_.nodes[i];
            if (node.parent != parent || node.align != alignment || !controls_[i]) continue;
            Bounds next = node.bounds;
            if (mainRoot) {
                const int sideBand = sidebarWidth ? sidebarWidth + 4 : 0;
                const int bodyHeight = height - toolbarHeight - 22;
                if (node.kind == Kind::ToolBar) next = {0, 0, width, 34};
                if (node.kind == Kind::StatusBar) next = {0, height - 22, width, 22};
                if (node.kind == Kind::TreeView) next = {0, toolbarHeight, sidebarWidth, bodyHeight};
                if (node.kind == Kind::Splitter) next = {sidebarWidth, toolbarHeight, sideBand - sidebarWidth, bodyHeight};
                if (node.kind == Kind::Panel) next = {sideBand, toolbarHeight, width - sideBand, bodyHeight};
            } else if (mainContent) {
                const int divider = detailsHeight ? 4 : 0;
                const int listHeight = height - detailsHeight - divider;
                if (node.kind == Kind::ListView) next = {0, 0, width, listHeight};
                if (node.kind == Kind::Splitter) next = {0, listHeight, width, divider};
                if (node.kind == Kind::PageControl) next = {0, height - detailsHeight, width, detailsHeight};
            } else if (node.kind == Kind::TabSheet) {
                RECT page = pixels;
                if (form_.nodes[parent].name != L"PageControlSettings")
                    TabCtrl_AdjustRect(window, FALSE, &page);
                next = {MulDiv(page.left, 96, dpi_), MulDiv(page.top, 96, dpi_),
                    MulDiv(page.right - page.left, 96, dpi_), MulDiv(page.bottom - page.top, 96, dpi_)};
            } else if (alignment == Align::Top || alignment == Align::Bottom) {
                next.x = available.x;
                next.width = available.width;
                next.y = alignment == Align::Top ? available.y : available.y + available.height - next.height;
                if (alignment == Align::Top) available.y += next.height;
                available.height -= next.height;
            } else if (alignment == Align::Left) {
                next = {available.x, available.y, next.width, available.height};
                available.x += next.width;
                available.width -= next.width;
            } else if (alignment == Align::Client) {
                next = available;
            } else {
                if (next.width < 0 || next.height < 0) {
                    HDC dc = GetDC(window);
                    const auto original = SelectObject(dc, font_);
                    SIZE size{};
                    const auto text = Tr(node.text);
                    GetTextExtentPoint32W(dc, text, lstrlenW(text), &size);
                    SelectObject(dc, original);
                    ReleaseDC(window, dc);
                    if (next.width < 0) next.width = MulDiv(size.cx, 96, dpi_) + 3;
                    if (next.height < 0) next.height = MulDiv(size.cy, 96, dpi_) + 2;
                }
                const int horizontal = width - baseWidth;
                const int vertical = height - baseHeight;
                if (node.anchors & 4) ((node.anchors & 1) ? next.width : next.x) += horizontal;
                if (node.anchors & 8) ((node.anchors & 2) ? next.height : next.y) += vertical;
            }
            int referenceWidth = node.bounds.width;
            int referenceHeight = node.bounds.height;
            if (node.kind == Kind::TabSheet) {
                referenceWidth = baseWidth - (width - next.width);
                referenceHeight = baseHeight - (height - next.height);
            }
            Place(i, next, referenceWidth > 0 ? referenceWidth : next.width,
                referenceHeight > 0 ? referenceHeight : next.height);
        }
    }
}

void FormLayout::Place(int index, Bounds bounds, int baseWidth, int baseHeight)
{
    const HWND control = controls_[index];
    const auto scaled = Scale(bounds);
    const auto& node = form_.nodes[index];
    const int extraHeight = node.kind == Kind::ComboBox ? Scale(150) : 0;
    SetWindowPos(control, nullptr, scaled.x, scaled.y, std::max(0, scaled.width),
        std::max(0, scaled.height + extraHeight), SWP_NOACTIVATE | SWP_NOZORDER);
    if (node.kind == Kind::RadioGroup)
        for (int i = 0; i < node.itemCount; ++i)
            MoveWindow(GetDlgItem(control, FirstRadioOption + i), Scale(14), Scale(23 + 27 * i),
                std::max(0, scaled.width - Scale(28)), Scale(23), TRUE);
    if (node.kind == Kind::StatusBar) {
        const int versionLeft = std::max(0, scaled.width - Scale(115));
        const int first = versionLeft / 2;
        int widths[]{first, first + (versionLeft - first) / 2, versionLeft, -1};
        SendMessageW(control, SB_SETPARTS, std::size(widths), reinterpret_cast<LPARAM>(widths));
    }
    if (node.kind == Kind::Panel || node.kind == Kind::GroupBox ||
        node.kind == Kind::PageControl || node.kind == Kind::TabSheet)
        ArrangeChildren(index, control, baseWidth, baseHeight);
}

void FormLayout::SetDpi(UINT dpi)
{
    dpi_ = dpi;
    if (host_) ApplyAppearance();
}

void FormLayout::SetDark(bool dark)
{
    dark_ = dark;
    ApplyAppearance();
    Arrange();
}

void FormLayout::LoadIcons()
{
    if (&form_ != &ReferenceForm(ReferenceWindow::Main)) return;
    HIMAGELIST previous = icons_;
    const int size = Scale(20);
    icons_ = ImageList_Create(size, size, ILC_COLOR32 | ILC_MASK, 20, 0);
    ImageList_SetImageCount(icons_, 20);
    for (int i = 0; i < 20; ++i) {
        auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW((dark_ ? 300 : 200) + i), IMAGE_ICON, size, size, 0));
        if (icon) {
            ImageList_ReplaceIcon(icons_, i, icon);
            DestroyIcon(icon);
        }
    }
    SendMessageW(Find(L"ToolBarMain"), TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(icons_));
    SendMessageW(Find(L"ToolBarMain"), TB_SETBUTTONSIZE, 0, MAKELPARAM(Scale(34), Scale(30)));
    TreeView_SetImageList(Find(L"TreeViewSidebar"), icons_, TVSIL_NORMAL);
    ListView_SetImageList(Find(L"ListViewTorrents"), icons_, LVSIL_SMALL);
    TabCtrl_SetImageList(Find(L"PageControlDetails"), icons_);
    if (previous) ImageList_Destroy(previous);
}

void FormLayout::ApplyAppearance()
{
    HFONT previous = font_, previousBold = boldFont_;
    font_ = CreateFontW(-Scale(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    boldFont_ = CreateFontW(-Scale(16), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    if (surface_) DeleteObject(surface_);
    if (paper_) DeleteObject(paper_);
    surface_ = CreateSolidBrush(dark_ ? RGB(32, 32, 32) : GetSysColor(COLOR_BTNFACE));
    paper_ = CreateSolidBrush(dark_ ? RGB(39, 39, 39) : GetSysColor(COLOR_WINDOW));
    const COLORREF caption = dark_ ? RGB(32, 32, 32) : DWMWA_COLOR_DEFAULT;
    const COLORREF captionText = dark_ ? RGB(235, 235, 235) : DWMWA_COLOR_DEFAULT;
    const auto captionResult = DwmSetWindowAttribute(host_, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(host_, DWMWA_TEXT_COLOR, &captionText, sizeof(captionText));
    const BOOL darkTitle = dark_ && SUCCEEDED(captionResult);
    DwmSetWindowAttribute(host_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkTitle, sizeof(darkTitle));
    LoadIcons();
    for (std::size_t i = 0; i < form_.count; ++i) {
        const HWND control = controls_[i];
        if (!control) continue;
        const auto& node = form_.nodes[i];
        ApplyDarkControl(control, node.kind, dark_);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(node.flags & Bold ? boldFont_ : font_), TRUE);
        if (node.kind == Kind::ToolBar || node.kind == Kind::PageControl || node.kind == Kind::StatusBar)
            SetWindowTheme(control, dark_ ? L"DarkMode_Explorer" : nullptr, nullptr);
        if (node.kind == Kind::RadioGroup)
            for (int item = 0; item < node.itemCount; ++item)
                SendMessageW(GetDlgItem(control, FirstRadioOption + item), WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        if (node.kind == Kind::ListView || node.kind == Kind::TreeView) {
            SetWindowTheme(control, dark_ ? L"DarkMode_Explorer" : L"Explorer", nullptr);
            const COLORREF background = dark_ ? RGB(39, 39, 39) : GetSysColor(COLOR_WINDOW);
            const COLORREF foreground = dark_ ? RGB(235, 235, 235) : GetSysColor(COLOR_WINDOWTEXT);
            if (node.kind == Kind::TreeView) {
                TreeView_SetBkColor(control, background);
                TreeView_SetTextColor(control, foreground);
            } else {
                ListView_SetBkColor(control, node.name == L"ListViewTorrents" && !dark_ ?
                    GetSysColor(COLOR_BTNFACE) : background);
                ListView_SetTextBkColor(control, CLR_NONE);
                ListView_SetTextColor(control, foreground);
                for (int column = 0; column < node.itemCount; ++column)
                    ListView_SetColumnWidth(control, column, Scale(node.items[column].width));
            }
        }
    }
    if (previous) DeleteObject(previous);
    if (previousBold) DeleteObject(previousBold);
    RedrawWindow(host_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

HBRUSH FormLayout::ControlColor(UINT message, HDC dc, HWND control) const
{
    if (message == WM_CTLCOLORDLG) return surface_;
    const auto* node = Command(GetDlgCtrlID(control));
    const bool lightPage = &form_ == &ReferenceForm(ReferenceWindow::Main) && node &&
        (node->kind == Kind::TabSheet || node->name == L"PanelGeneral" ||
         node->name == L"MemoInfo" || node->name == L"LabelProgress" ||
         node->name == L"PaintBoxBlocks" || node->name == L"LabelBlockLegend");
    const bool paper = message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX || lightPage ||
        (node && (node->kind == Kind::Edit || node->kind == Kind::Memo));
    SetTextColor(dc, dark_ ? RGB(235, 235, 235) : GetSysColor(COLOR_WINDOWTEXT));
    SetBkColor(dc, dark_ ? (paper ? RGB(39, 39, 39) : RGB(32, 32, 32)) :
        GetSysColor(paper ? COLOR_WINDOW : COLOR_BTNFACE));
    SetBkMode(dc, TRANSPARENT);
    return paper ? paper_ : surface_;
}

void FormLayout::MinimumSize(MINMAXINFO& limits) const
{
    if (form_.minWidth) limits.ptMinTrackSize.x = Scale(form_.minWidth);
    if (form_.minHeight) limits.ptMinTrackSize.y = Scale(form_.minHeight);
}
