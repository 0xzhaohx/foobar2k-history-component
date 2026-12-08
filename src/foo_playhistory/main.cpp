#include "stdafx.h"

#include "history.h"
#include "historyview.h"

#include <commdlg.h>

#include <filesystem>
#include <fstream>
#include <string>

DECLARE_COMPONENT_VERSION("Song Play History", "0.5.8",
                          "Logs each play longer than a configurable threshold with start/end "
                          "time into an sqlite database, and shows the history in a panel "
                          "(<profile>/song_history/).");

VALIDATE_COMPONENT_FILENAME("foo_playhistory.dll");

namespace {

const HistoryLog g_log;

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
HBRUSH g_history_brush = nullptr;

LRESULT CALLBACK history_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_SIZE:
            if (g_history_list && IsWindow(g_history_list))
                MoveWindow(g_history_list, 0, 0, LOWORD(lparam), HIWORD(lparam), TRUE);
            return 0;
        case WM_ERASEBKGND:
            if (g_history_brush) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                FillRect(reinterpret_cast<HDC>(wparam), &rc, g_history_brush);
                return 1;
            }
            break;
        case history_view::kReloadMessage:
            history_view::fill(g_history_list);
            return 0;
        case history_view::kThemeMessage:
            if (g_history_brush) DeleteObject(g_history_brush);
            g_history_brush = CreateSolidBrush(history_view::background_color());
            history_view::apply_theme(g_history_list);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        case WM_NOTIFY: {
            auto* header = reinterpret_cast<NMHDR*>(lparam);
            if (header->hwndFrom == g_history_list &&
                header->code == static_cast<UINT>(LVN_COLUMNCLICK)) {
                auto* view = reinterpret_cast<NMLISTVIEW*>(lparam);
                history_view::column_clicked(g_history_list, view->iSubItem);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_NCDESTROY:
            history_view::detach(hwnd);
            g_history_hwnd = nullptr;
            g_history_list = nullptr;
            if (g_history_brush) DeleteObject(g_history_brush);
            g_history_brush = nullptr;
            break;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void show_history_window() {
    if (g_history_hwnd && IsWindow(g_history_hwnd)) {
        history_view::fill(g_history_list);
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
        wc.lpszClassName = L"foo_playhistory_window";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        registered = true;
    }

    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    constexpr int width = 960;
    constexpr int height = 540;
    const int x = area.left + ((area.right - area.left) - width) / 2;
    const int y = area.top + ((area.bottom - area.top) - height) / 2;

    HWND hwnd = CreateWindowExW(0, L"foo_playhistory_window", L"Song Play History",
                                WS_OVERLAPPEDWINDOW, x, y, width, height, nullptr, nullptr, instance,
                                nullptr);
    if (!hwnd) return;
    g_history_hwnd = hwnd;

    g_history_list = history_view::create_list(hwnd);
    if (!g_history_list) {
        DestroyWindow(hwnd);
        return;
    }
    RECT client{};
    GetClientRect(hwnd, &client);
    MoveWindow(g_history_list, 0, 0, client.right, client.bottom, TRUE);
    g_history_brush = CreateSolidBrush(history_view::background_color());

    ShowWindow(hwnd, SW_SHOW);
    history_view::attach(hwnd, g_history_list);
}

void close_history_window() {
    if (g_history_hwnd && IsWindow(g_history_hwnd)) DestroyWindow(g_history_hwnd);
}

// ---------------- export ----------------

void export_history_txt() {
    wchar_t path[MAX_PATH] = L"play_history.txt";
    const HWND owner =
        (g_history_hwnd && IsWindow(g_history_hwnd)) ? g_history_hwnd : core_api::get_main_window();
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"Text files (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&dialog)) return;

    const auto sessions = HistoryLog::recent_sessions(1000000);
    std::ofstream out(std::filesystem::path(path), std::ios::binary);
    if (!out) {
        MessageBoxW(owner, L"Could not create the file.", L"Play History", MB_OK | MB_ICONERROR);
        return;
    }
    out.write("\xEF\xBB\xBF", 3);
    out << "Artist\tAlbum\tTitle\tPlay Started\tPlay Ended\tPlayed (s)\tLength\tPath\r\n";
    for (const PlaySession& s : sessions) {
        out << s.artist << '\t' << s.album << '\t' << s.title << '\t' << s.started_at << '\t'
            << s.ended_at << '\t' << s.played_seconds << '\t' << s.length << '\t' << s.path
            << "\r\n";
    }
    out.close();
    if (!out) {
        MessageBoxW(owner, L"Could not write the file.", L"Play History", MB_OK | MB_ICONERROR);
        return;
    }
    const std::wstring saved = std::wstring(L"Exported to\n") + path;
    MessageBoxW(owner, saved.c_str(), L"Play History", MB_OK | MB_ICONINFORMATION);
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
            history_view::notify_changed();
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
        history_view::notify_changed();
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
    void on_init() override {
        HistoryLog::ensure_initialized();
        history_view::install_theme_callbacks();
    }

    void on_quit() override {
        close_history_window();
        history_view::uninstall_theme_callbacks();
    }
};

static const GUID guid_menu_group = {0x9d1c7a52, 0x3b64, 0x4e0e, {0x8f, 0x21, 0x5c, 0x0a, 0x77, 0x3e, 0x91, 0xb4}};
static const GUID guid_menu_export = {0x41e7b3c9, 0x6d28, 0x4f52, {0xa4, 0x8b, 0x19, 0x36, 0x52, 0xce, 0x7d, 0x10}};
static const GUID guid_cmd_history = {0xc4a3f0b8, 0x27d5, 0x4a9a, {0xb6, 0x3d, 0x1e, 0x88, 0x52, 0x40, 0x9f, 0x17}};
static const GUID guid_cmd_export = {0x7a54d0e6, 0x8c31, 0x4b79, {0x93, 0x2f, 0x6e, 0xc4, 0x05, 0x71, 0x28, 0xad}};

static mainmenu_group_popup_factory g_menu_group(guid_menu_group, mainmenu_groups::view,
                                                 mainmenu_commands::sort_priority_last,
                                                 "Play History");
static mainmenu_group_popup_factory g_menu_export(guid_menu_export, guid_menu_group,
                                                  mainmenu_commands::sort_priority_base + 1,
                                                  "Export");

class menu_commands_open : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 1; }

    GUID get_command(t_uint32 index) override {
        PFC_ASSERT(index == 0);
        return guid_cmd_history;
    }

    void get_name(t_uint32 index, pfc::string_base& out) override {
        PFC_ASSERT(index == 0);
        out = "Open History";
    }

    bool get_description(t_uint32, pfc::string_base& out) override {
        out = "Open the playback history window";
        return true;
    }

    t_uint32 get_sort_priority() override { return sort_priority_base; }

    GUID get_parent() override { return guid_menu_group; }

    void execute(t_uint32 index, service_ptr_t<service_base>) override {
        PFC_ASSERT(index == 0);
        HistoryLog::ensure_initialized();
        show_history_window();
    }
};

class menu_commands_export : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 1; }

    GUID get_command(t_uint32 index) override {
        PFC_ASSERT(index == 0);
        return guid_cmd_export;
    }

    void get_name(t_uint32 index, pfc::string_base& out) override {
        PFC_ASSERT(index == 0);
        out = "txt";
    }

    bool get_description(t_uint32, pfc::string_base& out) override {
        out = "Export the playback history to a text file";
        return true;
    }

    GUID get_parent() override { return guid_menu_export; }

    void execute(t_uint32 index, service_ptr_t<service_base>) override {
        PFC_ASSERT(index == 0);
        HistoryLog::ensure_initialized();
        export_history_txt();
    }
};

}  // namespace

FB2K_SERVICE_FACTORY(play_callback_history);
FB2K_SERVICE_FACTORY(initquit_history);
static mainmenu_commands_factory_t<menu_commands_open> g_menu_commands_open_factory;
static mainmenu_commands_factory_t<menu_commands_export> g_menu_commands_export_factory;
