#include "stdafx.h"

#include "history.h"
#include "historyview.h"

#include <ui_extension.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace history_view {
namespace {

struct Entry {
    HWND owner;
    HWND list;
    int sort_column = -1;
    bool sort_ascending = true;
    ULONGLONG last_click = 0;
    size_t loaded;
    bool has_more = false;
    bool loading = false;
};

const wchar_t* const kColumnNames[] = {L"Artist",       L"Album",      L"Title",  L"Play Started",
                                       L"Play Ended",   L"Played (s)", L"Length", L"Path"};
const int kColumnWidths[] = {160, 180, 300, 150, 150, 80, 80, 320};
constexpr int kColumnCount = static_cast<int>(sizeof(kColumnNames) / sizeof(kColumnNames[0]));
// Rows shown at once grow by kPageSize whenever the list is scrolled to the bottom,
// so opening the window stays fast even with a very long history.
constexpr size_t kInitialRows = 1000;
constexpr size_t kPageSize = 500;
constexpr UINT_PTR kListSubclassId = 0x5057;

std::vector<Entry> g_entries;
HFONT g_font = nullptr;

Entry* find_entry(HWND list) {
    for (Entry& entry : g_entries) {
        if (entry.list == list) return &entry;
    }
    return nullptr;
}

std::string lower_ascii(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

double seconds_of(const std::string& text) {
    try {
        return std::stod(text);
    } catch (...) {
        return 0.0;
    }
}

int length_seconds(const std::string& text) {
    const auto colon = text.find(':');
    if (colon == std::string::npos) return static_cast<int>(seconds_of(text));
    return std::atoi(text.substr(0, colon).c_str()) * 60 +
           std::atoi(text.substr(colon + 1).c_str());
}

const std::string& text_field(const PlaySession& s, int column) {
    switch (column) {
        case 0:
            return s.artist;
        case 1:
            return s.album;
        case 2:
            return s.title;
        case 3:
            return s.started_at;
        case 4:
            return s.ended_at;
        case 7:
            return s.path;
        default:
            return s.title;
    }
}

bool row_less(const PlaySession& a, const PlaySession& b, int column) {
    switch (column) {
        case 3:
            return a.started_at < b.started_at;
        case 4:
            return a.ended_at < b.ended_at;
        case 5:
            return seconds_of(a.played_seconds) < seconds_of(b.played_seconds);
        case 6:
            return length_seconds(a.length) < length_seconds(b.length);
        default:
            return lower_ascii(text_field(a, column)) < lower_ascii(text_field(b, column));
    }
}

void update_sort_indicator(const Entry& entry) {
    const HWND header = ListView_GetHeader(entry.list);
    if (!header) return;
    for (int i = 0; i < kColumnCount; ++i) {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        if (!Header_GetItem(header, i, &item)) continue;
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == entry.sort_column)
            item.fmt |= entry.sort_ascending ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(header, i, &item);
    }
}

std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int len =
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

std::string to_utf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                                        nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len,
                        nullptr, nullptr);
    return out;
}

struct Theme {
    COLORREF background = GetSysColor(COLOR_WINDOW);
    COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
    COLORREF selection_background = GetSysColor(COLOR_HIGHLIGHT);
    COLORREF selection_text = GetSysColor(COLOR_HIGHLIGHTTEXT);
    bool dark = false;
};

// Theme queried once per paint cycle so custom draw does not hit the UI services per row.
Theme g_draw_theme;

COLORREF query_colour(ui_config_manager::ptr& api, const GUID& what, int sys_index) {
    t_ui_color value = 0;
    if (api->query_color(what, value)) return value;
    return api->getSysColor(sys_index);
}

// Readable text colour for an arbitrary selection background.
COLORREF contrast_text(COLORREF background) {
    const int luminance = (GetRValue(background) * 299 + GetGValue(background) * 587 +
                           GetBValue(background) * 114) / 1000;
    return luminance > 140 ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

// Colours of the active UI. ui_config_manager reflects the foobar2000 theme (theme.fth), whose
// ui_color_background is the playlist's black and whose ui_color_highlight is the orange used for
// the selected playlist row. ui_color_selection is a separate, darker colour that does not match
// the playlist, so it is only a fallback. The Columns UI helper is used only when no
// ui_config_manager is available at all.
Theme current_theme() {
    Theme theme;
    if (auto api = ui_config_manager::tryGet(); api.is_valid()) {
        theme.background = query_colour(api, ui_color_background, COLOR_WINDOW);
        theme.text = query_colour(api, ui_color_text, COLOR_WINDOWTEXT);
        t_ui_color value = 0;
        if (api->query_color(ui_color_highlight, value))
            theme.selection_background = value;
        else if (api->query_color(ui_color_selection, value))
            theme.selection_background = value;
        else
            theme.selection_background = api->getSysColor(COLOR_HIGHLIGHT);
        theme.selection_text = contrast_text(theme.selection_background);
        theme.dark = api->is_dark_mode();
        return theme;
    }
    try {
        cui::colours::helper colours;
        theme.background = colours.get_colour(cui::colours::colour_background);
        theme.text = colours.get_colour(cui::colours::colour_text);
        theme.selection_background = colours.get_colour(cui::colours::colour_selection_background);
        theme.selection_text = colours.get_colour(cui::colours::colour_selection_text);
        theme.dark = colours.is_dark_mode_active();
    } catch (...) {
    }
    return theme;
}

HFONT make_font() {
    if (auto api = ui_config_manager::tryGet(); api.is_valid()) {
        if (const t_ui_font font = api->query_font(ui_font_lists)) {
            LOGFONTW logfont{};
            if (GetObjectW(font, static_cast<int>(sizeof(logfont)), &logfont)) return CreateFontIndirectW(&logfont);
        }
    }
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

class theme_listener : public cui::colours::common_callback,
                       public cui::fonts::common_callback,
                       public ui_config_callback {
public:
    void on_colour_changed(uint32_t) const override { notify_theme_changed(); }
    void on_bool_changed(uint32_t) const override { notify_theme_changed(); }
    void on_font_changed(uint32_t) const override {
        refresh_font();
        notify_theme_changed();
    }
    void ui_colors_changed() override { notify_theme_changed(); }
    void ui_fonts_changed() override {
        refresh_font();
        notify_theme_changed();
    }
};

theme_listener g_theme_listener;
bool g_cui_callbacks_registered = false;
bool g_ui_config_registered = false;

}  // namespace

HWND create_list(HWND parent) {
    const HWND list = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                      WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL |
                                          LVS_SHOWSELALWAYS,
                                      0, 0, 0, 0, parent, nullptr, core_api::get_my_instance(),
                                      nullptr);
    if (!list) return nullptr;
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    for (int i = 0; i < kColumnCount; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        column.cx = kColumnWidths[i];
        column.iSubItem = i;
        column.fmt = (i == 5 || i == 6) ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.pszText = const_cast<wchar_t*>(kColumnNames[i]);
        ListView_InsertColumn(list, i, &column);
    }
    return list;
}

void fill_impl(HWND list, bool preserve_scroll) {
    if (!list || !IsWindow(list)) return;
    Entry* entry = find_entry(list);
    const size_t loaded = entry ? entry->loaded : kInitialRows;

    // Remember which row is at the visual top so growing the list keeps the view in place.
    int saved_top = -1;
    int saved_y = 0;
    if (preserve_scroll) {
        saved_top = ListView_GetTopIndex(list);
        RECT rc{};
        if (saved_top < 0 || !ListView_GetItemRect(list, saved_top, &rc, LVIR_BOUNDS))
            saved_top = -1;
        else
            saved_y = rc.top;
    }

    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    // Ask for one row more than currently shown to learn whether more rows exist.
    auto sessions = HistoryLog::recent_sessions(loaded + 1);
    const bool has_more = sessions.size() > loaded;
    if (has_more) sessions.resize(loaded);
    if (entry) entry->has_more = has_more;
    if (entry && entry->sort_column >= 0) {
        const int column = entry->sort_column;
        const bool ascending = entry->sort_ascending;
        std::stable_sort(sessions.begin(), sessions.end(),
                         [column, ascending](const PlaySession& a, const PlaySession& b) {
                             return ascending ? row_less(a, b, column) : row_less(b, a, column);
                         });
    }
    for (size_t i = 0; i < sessions.size(); ++i) {
        const PlaySession& s = sessions[i];
        const std::wstring artist = to_wide(s.artist);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(artist.c_str());
        const int row = ListView_InsertItem(list, &item);
        if (row < 0) continue;
        const std::wstring album = to_wide(s.album);
        ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(album.c_str()));
        const std::wstring title = to_wide(s.title);
        ListView_SetItemText(list, row, 2, const_cast<wchar_t*>(title.c_str()));
        const std::wstring started = to_wide(s.started_at);
        ListView_SetItemText(list, row, 3, const_cast<wchar_t*>(started.c_str()));
        const std::wstring ended = to_wide(s.ended_at);
        ListView_SetItemText(list, row, 4, const_cast<wchar_t*>(ended.c_str()));
        const std::wstring played = to_wide(s.played_seconds);
        ListView_SetItemText(list, row, 5, const_cast<wchar_t*>(played.c_str()));
        const std::wstring length = to_wide(s.length);
        ListView_SetItemText(list, row, 6, const_cast<wchar_t*>(length.c_str()));
        const std::wstring path = to_wide(s.path);
        ListView_SetItemText(list, row, 7, const_cast<wchar_t*>(path.c_str()));
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);

    // Put the remembered row back where it was. Rows only grow at the bottom in the
    // default newest-first order, so this restores the exact scroll position.
    if (saved_top >= 0 && saved_top < ListView_GetItemCount(list)) {
        RECT rc{};
        if (ListView_GetItemRect(list, saved_top, &rc, LVIR_BOUNDS)) {
            const int delta = rc.top - saved_y;
            if (delta != 0) ListView_Scroll(list, 0, delta);
        }
    }
    InvalidateRect(list, nullptr, TRUE);
}

void maybe_load_more(HWND list) {
    Entry* entry = find_entry(list);
    if (!entry || !entry->has_more || entry->loading) return;
    const int count = ListView_GetItemCount(list);
    if (count <= 0) return;
    const int top = ListView_GetTopIndex(list);
    const int per_page = ListView_GetCountPerPage(list);
    if (top < 0 || top + per_page < count) return;
    entry->loading = true;
    entry->loaded += kPageSize;
    fill_impl(list, true);
    entry->loading = false;
}

LRESULT CALLBACK list_subclass_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR,
                                    DWORD_PTR) {
    const LRESULT result = DefSubclassProc(hwnd, msg, wparam, lparam);
    switch (msg) {
        case WM_VSCROLL:
        case WM_MOUSEWHEEL:
        case WM_KEYDOWN:
            maybe_load_more(hwnd);
            break;
        default:
            break;
    }
    return result;
}

void fill(HWND list) {
    fill_impl(list, false);
}

void column_clicked(HWND list, int column) {
    Entry* entry = find_entry(list);
    if (!entry || column < 0 || column >= kColumnCount) return;
    const ULONGLONG now = GetTickCount64();
    if (entry->last_click && now - entry->last_click < GetDoubleClickTime()) return;
    entry->last_click = now;
    if (entry->sort_column == column)
        entry->sort_ascending = !entry->sort_ascending;
    else {
        entry->sort_column = column;
        entry->sort_ascending = true;
    }
    update_sort_indicator(*entry);
    fill(list);
}

void activate(HWND list, int item) {
    if (!list || !IsWindow(list) || item < 0) return;

    wchar_t path_w[4096] = L"";
    ListView_GetItemText(list, item, 7, path_w, static_cast<int>(sizeof(path_w) / sizeof(wchar_t)));
    const std::string path = to_utf8(path_w);
    if (path.empty()) return;

    const metadb_handle_ptr handle = metadb::get()->handle_create(path.c_str(), 0);
    if (!handle.is_valid()) return;

    playlist_manager::ptr manager = playlist_manager::get();
    t_size playlist = manager->get_active_playlist();
    if (playlist == pfc::infinite_size) {
        playlist = manager->create_playlist("Song Play History", strlen("Song Play History"),
                                            pfc::infinite_size);
        if (playlist == pfc::infinite_size) return;
        manager->set_active_playlist(playlist);
    }

    const t_size count = manager->activeplaylist_get_item_count();
    t_size index = pfc::infinite_size;
    for (t_size i = 0; i < count; ++i) {
        const metadb_handle_ptr existing = manager->activeplaylist_get_item_handle(i);
        if (existing.is_valid() && metadb::path_compare(existing->get_path(), path.c_str()) == 0) {
            index = i;
            break;
        }
    }

    if (index == pfc::infinite_size) {
        // No copy in the playlist yet: put it right after the focused item, like a manual
        // track change would.
        t_size base = manager->activeplaylist_get_focus_item();
        if (base == pfc::infinite_size || base >= count)
            base = count;
        else
            base += 1;
        metadb_handle_list items;
        items.add_item(handle);
        manager->activeplaylist_undo_backup();
        index = manager->activeplaylist_insert_items(base, items, pfc::bit_array_true());
        if (index == pfc::infinite_size) return;
    }

    restart_playback_session();
    manager->activeplaylist_set_focus_item(index);
    manager->activeplaylist_ensure_visible(index);
    // Execute the same action a double-click in the playlist would, so this exact item starts
    // playing (play_start(track_command_play) only restarts the current track).
    manager->playlist_execute_default_action(playlist, index);
}

LRESULT custom_draw(HWND, NMLVCUSTOMDRAW* draw) {
    if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) {
        g_draw_theme = current_theme();
        return CDRF_NOTIFYITEMDRAW;
    }
    if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
        if ((draw->nmcd.uItemState & CDIS_SELECTED) != 0) {
            draw->clrTextBk = g_draw_theme.selection_background;
            draw->clrText = g_draw_theme.selection_text;
            // Apply the row colours in this same draw pass. Returning CDRF_DODEFAULT makes the
            // ListView paint the stock highlight first and overpaint it, which flashes the system
            // selection colour the first time a row is selected.
            return CDRF_NEWFONT;
        }
    }
    return CDRF_DODEFAULT;
}

void apply_theme(HWND list) {
    if (!list || !IsWindow(list)) return;
    const Theme theme = current_theme();
    ListView_SetBkColor(list, theme.background);
    ListView_SetTextBkColor(list, theme.background);
    ListView_SetTextColor(list, theme.text);

    SetWindowTheme(list, theme.dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    if (const HWND header = ListView_GetHeader(list))
        SetWindowTheme(header, theme.dark ? L"DarkMode_Explorer" : nullptr, nullptr);

    if (!g_font) refresh_font();
    if (g_font) {
        SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
        if (const HWND header = ListView_GetHeader(list))
            SendMessageW(header, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
    InvalidateRect(list, nullptr, TRUE);
}

COLORREF background_color() {
    return current_theme().background;
}

void attach(HWND owner, HWND list) {
    if (!owner || !list) return;
    detach(owner);
    Entry entry{owner, list};
    entry.loaded = kInitialRows;
    g_entries.push_back(entry);
    SetWindowSubclass(list, list_subclass_proc, kListSubclassId, 0);
    apply_theme(list);
    fill(list);
}

void detach(HWND owner) {
    for (auto it = g_entries.begin(); it != g_entries.end(); ++it) {
        if (it->owner == owner) {
            if (it->list && IsWindow(it->list))
                RemoveWindowSubclass(it->list, list_subclass_proc, kListSubclassId);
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
    if (!g_cui_callbacks_registered) {
        try {
            static_api_ptr_t<cui::colours::manager> colours;
            colours->register_common_callback(&g_theme_listener);
            static_api_ptr_t<cui::fonts::manager> fonts;
            fonts->register_common_callback(&g_theme_listener);
            g_cui_callbacks_registered = true;
        } catch (...) {
        }
    }
    if (!g_ui_config_registered) {
        if (auto api = ui_config_manager::tryGet(); api.is_valid()) {
            api->add_callback(&g_theme_listener);
            g_ui_config_registered = true;
        }
    }
}

void uninstall_theme_callbacks() {
    if (g_ui_config_registered) {
        if (auto api = ui_config_manager::tryGet(); api.is_valid())
            api->remove_callback(&g_theme_listener);
        g_ui_config_registered = false;
    }
    if (!g_cui_callbacks_registered) return;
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
    g_cui_callbacks_registered = false;
}

}  // namespace history_view
