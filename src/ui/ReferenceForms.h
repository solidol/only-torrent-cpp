// +-------------------------------------------------+
// | EN  Defines the data model for reference forms. |
// | UK  Визначає модель даних форм еталона.         |
// +-------------------------------------------------+
#pragma once
#include <cstddef>
#include <string_view>

enum class Kind {
    Panel, Splitter, ToolBar, ToolButton, StatusBar, TreeView, PageControl, TabSheet,
    Label, PaintBox, Memo, ListView, Button, GroupBox, ComboBox, Edit, CheckBox,
    ProgressBar, RadioGroup, MainMenu, MenuItem, PopupMenu
};
enum class Align { None, Top, Bottom, Left, Client };

struct Bounds { int x, y, width, height; };
struct Item { const wchar_t* text; int width; };
struct Node {
    Kind kind;
    int parent;
    std::wstring_view name;
    const wchar_t* text;
    Bounds bounds;
    Align align;
    int anchors, flags, icon, selection, shortcut;
    const Item* items;
    int itemCount;
    const wchar_t* hint;
};
struct Form {
    const wchar_t* title;
    int width, height, minWidth, minHeight;
    bool resizable;
    const Node* nodes;
    std::size_t count;
};

enum class ReferenceWindow { Main, AddTorrent, AddLink, ImportTasks, Preferences, About, Updater, Uninstall };
const Form& ReferenceForm(ReferenceWindow window);
