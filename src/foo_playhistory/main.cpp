#include "stdafx.h"

#include "history.h"

#include <string>

DECLARE_COMPONENT_VERSION("Song Play History", "0.5.3",
                          "Logs each play longer than a configurable threshold with start/end "
                          "time into an sqlite database, and can show the history "
                          "(<profile>/song_history/).");

VALIDATE_COMPONENT_FILENAME("foo_playhistory.dll");

namespace {

const HistoryLog g_log;

constexpr size_t kPlaylistLimit = 1000;
constexpr size_t kWindowRowLimit = 1000;

std::string meta_value(const file_info& info, const char* name) {
    const char* v = info.meta_get(name, 0);
    return v ? v : "";
}

std::string file_name_of(const std::string& path) {
    size_t pos = path.find_last_of("/\\");
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

// ---------------- history window ----------------

HWND g_history_hwnd = nullptr;
HWND g_history_list = nullptr;

std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

void fill_history_list() {
    if (!g_history_list || !IsWindow(g_history_list)) return;
    SendMessageW(g_history_list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_history_list);
    const auto sessions = HistoryLog::recent_sessions(kWindowRowLimit);
    for (size_t i = 0; i < sessions.size(); ++i) {
        const PlaySession& s = sessions[i];
        std::wstring started = to_wide(s.started_at);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = started.data();
        const int row = ListView_InsertItem(g_history_list, &item);
        if (row < 0) continue;
        std::wstring ended = to_wide(s.ended_at);
        ListView_SetItemText(g_history_list, row, 1, ended.data());
        std::wstring played = to_wide(s.played_seconds);
        ListView_SetItemText(g_history_list, row, 2, played.data());
        std::wstring length = to_wide(s.length);
        ListView_SetItemText(g_history_list, row, 3, length.data());
        std::wstring artist = to_wide(s.artist);
        ListView_SetItemText(g_history_list, row, 4, artist.data());
        std::wstring album = to_wide(s.album);
        ListView_SetItemText(g_history_list, row, 5, album.data());
        std::wstring title = to_wide(s.title);
        ListView_SetItemText(g_history_list, row, 6, title.data());
        std::wstring path = to_wide(s.path);
        ListView_SetItemText(g_history_list, row, 7, path.data());
    }
    SendMessageW(g_history_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_history_list, nullptr, TRUE);
}

void refresh_history_window() {
    fill_history_list();
}

LRESULT CALLBACK history_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_SIZE:
            if (g_history_list && IsWindow(g_history_list)) {
                MoveWindow(g_history_list, 0, 0, LOWORD(lparam), HIWORD(lparam), TRUE);
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_NCDESTROY:
            g_history_hwnd = nullptr;
            g_history_list = nullptr;
            break;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void show_history_window() {
    if (g_history_hwnd && IsWindow(g_history_hwnd)) {
        fill_history_list();
        ShowWindow(g_history_hwnd, SW_SHOW);
        SetForegroundWindow(g_history_hwnd);
        return;
    }

    static bool registered = false;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = history_wnd_proc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = L"foo_playhistory_window";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        registered = true;
    }

    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    const int width = 960;
    const int height = 540;
    const int x = area.left + ((area.right - area.left) - width) / 2;
    const int y = area.top + ((area.bottom - area.top) - height) / 2;

    HWND hwnd = CreateWindowExW(0, L"foo_playhistory_window", L"Song Play History",
                                WS_OVERLAPPEDWINDOW, x, y, width, height, nullptr, nullptr, instance,
                                nullptr);
    if (!hwnd) return;
    g_history_hwnd = hwnd;

    g_history_list = CreateWindowExW(
        0, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 0, 0, width, height,
        hwnd, reinterpret_cast<HMENU>(1001), instance, nullptr);
    if (!g_history_list) {
        DestroyWindow(hwnd);
        return;
    }
    ListView_SetExtendedListViewStyle(g_history_list,
                                      LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

    struct Column {
        const wchar_t* name;
        int width;
    };
    const Column columns[] = {{L"Started", 150}, {L"Ended", 150},  {L"Played (s)", 80},
                              {L"Length", 80},   {L"Artist", 160}, {L"Album", 180},
                              {L"Title", 260},   {L"Path", 320}};
    for (int i = 0; i < 8; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        column.cx = columns[i].width;
        column.iSubItem = i;
        column.pszText = const_cast<wchar_t*>(columns[i].name);
        ListView_InsertColumn(g_history_list, i, &column);
    }

    RECT client{};
    GetClientRect(hwnd, &client);
    MoveWindow(g_history_list, 0, 0, client.right, client.bottom, TRUE);

    ShowWindow(hwnd, SW_SHOW);
    fill_history_list();
}

void close_history_window() {
    if (g_history_hwnd && IsWindow(g_history_hwnd)) DestroyWindow(g_history_hwnd);
}

// ---------------- playlist ----------------

// Builds (or rebuilds) a playlist from the recorded history, newest play first.
void rebuild_history_playlist() {
    const auto paths = HistoryLog::recent_plays(kPlaylistLimit);
    if (paths.empty()) return;

    auto db = metadb::get();
    metadb_handle_list items;
    for (const auto& path : paths) items.add_item(db->handle_create(path.c_str(), 0));

    auto plm = playlist_manager::get();
    const std::string name = HistoryLog::playlist_name();
    t_size index = plm->find_playlist(name.c_str(), pfc::infinite_size);
    if (index == pfc::infinite_size)
        index = plm->create_playlist(name.c_str(), pfc::infinite_size, pfc::infinite_size);
    if (index == pfc::infinite_size) {
        console::printf("[Song Play History] could not create playlist");
        return;
    }
    plm->playlist_clear(index);
    plm->playlist_insert_items(index, 0, items, bit_array_false());
    plm->set_active_playlist(index);
    plm->activeplaylist_set_focus_item(0);
}

// Keeps an already-created History playlist current while tracks play.
void push_played_track(const std::string& path) {
    auto plm = playlist_manager::get();
    const std::string name = HistoryLog::playlist_name();
    const t_size index = plm->find_playlist(name.c_str(), pfc::infinite_size);
    if (index == pfc::infinite_size) return;

    metadb_handle_list items;
    items.add_item(metadb::get()->handle_create(path.c_str(), 0));
    plm->playlist_insert_items(index, 0, items, bit_array_false());
}

// ---------------- playback hooks ----------------

class play_callback_history : public play_callback_static {
public:
    unsigned get_flags() override {
        return flag_on_playback_new_track | flag_on_playback_time | flag_on_playback_stop;
    }

    void on_playback_new_track(metadb_handle_ptr p_track) override {
        finish_session();
        current_ = p_track;
        logged_ = false;
        row_id_ = 0;
        played_time_ = 0;
        started_at_ = HistoryLog::now();
        threshold_ = HistoryLog::min_play_seconds();
    }

    void on_playback_time(double p_time) override {
        played_time_ = p_time;
        if (logged_ || !current_.is_valid()) return;
        if (p_time < threshold_) return;
        logged_ = true;

        try {
            const file_info& info = current_->get_info_ref()->info();
            std::string artist = meta_value(info, "artist");
            std::string title = meta_value(info, "title");
            std::string album = meta_value(info, "album");
            if (title.empty()) title = file_name_of(current_->get_path());
            if (artist.empty()) artist = meta_value(info, "album artist");

            row_id_ = g_log.record(started_at_, artist, album, title, current_->get_length(),
                                   current_->get_path());
            push_played_track(current_->get_path());
            refresh_history_window();
            console::printf("[Song Play History] logged: %s - %s", artist.c_str(), title.c_str());
        } catch (const std::exception& e) {
            console::printf("[Song Play History] failed: %s", e.what());
        }
    }

    void on_playback_stop(play_control::t_stop_reason) override {
        finish_session();
        current_.release();
        logged_ = false;
    }

    void on_playback_starting(play_control::t_track_command, bool) override {}
    void on_playback_seek(double) override {}
    void on_playback_pause(bool) override {}
    void on_playback_edited(metadb_handle_ptr) override {}
    void on_playback_dynamic_info(const file_info&) override {}
    void on_playback_dynamic_info_track(const file_info&) override {}
    void on_volume_change(float) override {}

private:
    void finish_session() {
        if (row_id_ == 0) return;
        HistoryLog::finish(row_id_, played_time_);
        row_id_ = 0;
        refresh_history_window();
    }

    metadb_handle_ptr current_;
    bool logged_ = false;
    long long row_id_ = 0;
    double played_time_ = 0;
    double threshold_ = 5.0;
    std::string started_at_;
};

class initquit_history : public initquit {
public:
    void on_init() override { HistoryLog::ensure_initialized(); }
    void on_quit() override { close_history_window(); }
};

static const GUID guid_menu_group = {0x9d1c7a52, 0x3b64, 0x4e0e, {0x8f, 0x21, 0x5c, 0x0a, 0x77, 0x3e, 0x91, 0xb4}};
static const GUID guid_cmd_history = {0xc4a3f0b8, 0x27d5, 0x4a9a, {0xb6, 0x3d, 0x1e, 0x88, 0x52, 0x40, 0x9f, 0x17}};

static mainmenu_group_factory g_menu_group(guid_menu_group, mainmenu_groups::view,
                                           mainmenu_commands::sort_priority_last);

class menu_commands_history : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 1; }

    GUID get_command(t_uint32 index) override {
        PFC_ASSERT(index == 0);
        return guid_cmd_history;
    }

    void get_name(t_uint32 index, pfc::string_base& out) override {
        PFC_ASSERT(index == 0);
        out = "History";
    }

    bool get_description(t_uint32, pfc::string_base& out) override {
        out = "Show playback history and refresh the history playlist";
        return true;
    }

    GUID get_parent() override { return guid_menu_group; }

    void execute(t_uint32 index, service_ptr_t<service_base>) override {
        PFC_ASSERT(index == 0);
        HistoryLog::ensure_initialized();
        rebuild_history_playlist();
        show_history_window();
    }
};

}  // namespace

FB2K_SERVICE_FACTORY(play_callback_history);
FB2K_SERVICE_FACTORY(initquit_history);
static mainmenu_commands_factory_t<menu_commands_history> g_menu_commands_history_factory;
