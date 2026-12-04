#include "stdafx.h"

#include "history.h"
#include "historyview.h"

#include <ui_extension.h>

#include <string>
#include <vector>

namespace history_view {
namespace {

struct Entry {
    HWND owner;
    HWND list;
};

const wchar_t* const kColumnNames[] = {L"Started", L"Ended", L"Played (s)", L"Length",
                                       L"Artist",  L"Album", L"Title",      L"Path"};
const int kColumnWidths[] = {150, 150, 80, 80, 160, 180, 260, 320};
constexpr int kColumnCount = static_cast<int>(sizeof(kColumnNames) / sizeof(kColumnNames[0]));
constexpr size_t kRowLimit = 1000;

std::vector<Entry> g_entries;
HFONT g_font = nullptr;

std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int len =
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

HFONT make_font() {
    try {
        static_api_ptr_t<cui::fonts::manager> fonts;
        if (HFONT font = fonts->get_font(cui::fonts::font_type_items)) return font;
    } catch (...) {
    }
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0))
        return CreateFontIndirectW(&metrics.lfMessageFont);
    return nullptr;
}

void set_list_font(const Entry& entry) {
    if (!g_font || !entry.list || !IsWindow(entry.list)) return;
    SendMessageW(entry.list, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    if (const HWND header = ListView_GetHeader(entry.list))
        SendMessageW(header, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
}

void refresh_font() {
    HFONT next = make_font();
    if (!next) return;
    HFONT previous = g_font;
    g_font = next;
    for (const Entry& entry : g_entries) set_list_font(entry);
    if (previous) DeleteObject(previous);
}

void notify_theme_changed() {
    for (const Entry& entry : g_entries) {
        if (IsWindow(entry.owner)) PostMessageW(entry.owner, kThemeMessage, 0, 0);
    }
}

class theme_listener : public cui::colours::common_callback, public cui::fonts::common_callback {
public:
    void on_colour_changed(uint32_t) const override { notify_theme_changed(); }
    void on_bool_changed(uint32_t) const override { notify_theme_changed(); }
    void on_font_changed(uint32_t) const override {
        refresh_font();
        notify_theme_changed();
    }
};

theme_listener g_theme_listener;
bool g_theme_callbacks_registered = false;

}  // namespace

HWND create_list(HWND parent) {
    const HWND list = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                      WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL |
                                          LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                                      0, 0, 0, 0, parent, nullptr, core_api::get_my_instance(),
                                      nullptr);
    if (!list) return nullptr;
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    for (int i = 0; i < kColumnCount; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        column.cx = kColumnWidths[i];
        column.iSubItem = i;
        column.fmt = (i == 2 || i == 3) ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.pszText = const_cast<wchar_t*>(kColumnNames[i]);
        ListView_InsertColumn(list, i, &column);
    }
    return list;
}

void fill(HWND list) {
    if (!list || !IsWindow(list)) return;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    const auto sessions = HistoryLog::recent_sessions(kRowLimit);
    for (size_t i = 0; i < sessions.size(); ++i) {
        const PlaySession& s = sessions[i];
        const std::wstring started = to_wide(s.started_at);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(started.c_str());
        const int row = ListView_InsertItem(list, &item);
        if (row < 0) continue;
        const std::wstring ended = to_wide(s.ended_at);
        ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(ended.c_str()));
        const std::wstring played = to_wide(s.played_seconds);
        ListView_SetItemText(list, row, 2, const_cast<wchar_t*>(played.c_str()));
        const std::wstring length = to_wide(s.length);
        ListView_SetItemText(list, row, 3, const_cast<wchar_t*>(length.c_str()));
        const std::wstring artist = to_wide(s.artist);
        ListView_SetItemText(list, row, 4, const_cast<wchar_t*>(artist.c_str()));
        const std::wstring album = to_wide(s.album);
        ListView_SetItemText(list, row, 5, const_cast<wchar_t*>(album.c_str()));
        const std::wstring title = to_wide(s.title);
        ListView_SetItemText(list, row, 6, const_cast<wchar_t*>(title.c_str()));
        const std::wstring path = to_wide(s.path);
        ListView_SetItemText(list, row, 7, const_cast<wchar_t*>(path.c_str()));
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
}

void apply_theme(HWND list) {
    if (!list || !IsWindow(list)) return;
    cui::colours::helper colours;
    const COLORREF background = colours.get_colour(cui::colours::colour_background);
    ListView_SetBkColor(list, background);
    ListView_SetTextBkColor(list, background);
    ListView_SetTextColor(list, colours.get_colour(cui::colours::colour_text));

    const bool dark = colours.is_dark_mode_active();
    SetWindowTheme(list, dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    if (const HWND header = ListView_GetHeader(list))
        SetWindowTheme(header, dark ? L"DarkMode_Explorer" : nullptr, nullptr);

    if (!g_font) refresh_font();
    if (g_font) {
        SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
        if (const HWND header = ListView_GetHeader(list))
            SendMessageW(header, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
    InvalidateRect(list, nullptr, TRUE);
}

COLORREF background_color() {
    cui::colours::helper colours;
    return colours.get_colour(cui::colours::colour_background);
}

void attach(HWND owner, HWND list) {
    if (!owner || !list) return;
    detach(owner);
    g_entries.push_back(Entry{owner, list});
    apply_theme(list);
    fill(list);
}

void detach(HWND owner) {
    for (auto it = g_entries.begin(); it != g_entries.end(); ++it) {
        if (it->owner == owner) {
            g_entries.erase(it);
            return;
        }
    }
}

void notify_changed() {
    for (const Entry& entry : g_entries) {
        if (IsWindow(entry.owner)) PostMessageW(entry.owner, kReloadMessage, 0, 0);
    }
}

void install_theme_callbacks() {
    if (g_theme_callbacks_registered) return;
    try {
        static_api_ptr_t<cui::colours::manager> colours;
        colours->register_common_callback(&g_theme_listener);
        static_api_ptr_t<cui::fonts::manager> fonts;
        fonts->register_common_callback(&g_theme_listener);
        g_theme_callbacks_registered = true;
    } catch (...) {
    }
}

void uninstall_theme_callbacks() {
    if (!g_theme_callbacks_registered) return;
    try {
        static_api_ptr_t<cui::colours::manager> colours;
        colours->deregister_common_callback(&g_theme_listener);
    } catch (...) {
    }
    try {
        static_api_ptr_t<cui::fonts::manager> fonts;
        fonts->deregister_common_callback(&g_theme_listener);
    } catch (...) {
    }
    g_theme_callbacks_registered = false;
}

}  // namespace history_view
