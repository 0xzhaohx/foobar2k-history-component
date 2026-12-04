#include "stdafx.h"

#include "history.h"

#include <string>

DECLARE_COMPONENT_VERSION("Song Play History", "0.5.0",
                          "Logs each track played longer than a configurable threshold into an "
                          "sqlite database and can build a playlist from the recorded history "
                          "(<profile>/song_history/).");

VALIDATE_COMPONENT_FILENAME("foo_playhistory.dll");

namespace {

const HistoryLog g_log;

constexpr size_t kPlaylistLimit = 1000;

std::string meta_value(const file_info& info, const char* name) {
    const char* v = info.meta_get(name, 0);
    return v ? v : "";
}

std::string file_name_of(const std::string& path) {
    size_t pos = path.find_last_of("/\\");
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

// Builds (or rebuilds) a playlist from the recorded history, newest play first.
void rebuild_history_playlist() {
    const auto paths = HistoryLog::recent_paths(kPlaylistLimit);
    if (paths.empty()) {
        popup_message::g_show("No playback history recorded yet.", "History");
        return;
    }

    auto db = metadb::get();
    metadb_handle_list items;
    for (const auto& path : paths) items.add_item(db->handle_create(path.c_str(), 0));

    auto plm = playlist_manager::get();
    const std::string name = HistoryLog::playlist_name();
    t_size index = plm->find_playlist(name.c_str(), pfc::infinite_size);
    if (index == pfc::infinite_size) index = plm->create_playlist(name.c_str(), pfc::infinite_size, pfc::infinite_size);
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

    const metadb_handle_ptr handle = metadb::get()->handle_create(path.c_str(), 0);
    t_size position = pfc::infinite_size;
    if (plm->playlist_find_item(index, handle, position) && position == 0) return;

    metadb_handle_list items;
    items.add_item(handle);
    if (position != pfc::infinite_size) {
        pfc::bit_array_bittable mask(plm->playlist_get_item_count(index));
        mask.set(position, true);
        plm->playlist_remove_items(index, mask);
    }
    plm->playlist_insert_items(index, 0, items, bit_array_false());
}

class play_callback_history : public play_callback_static {
public:
    unsigned get_flags() override {
        return flag_on_playback_new_track | flag_on_playback_time | flag_on_playback_stop;
    }

    void on_playback_new_track(metadb_handle_ptr p_track) override {
        current_ = p_track;
        logged_ = false;
        threshold_ = HistoryLog::min_play_seconds();
    }

    void on_playback_time(double p_time) override {
        if (logged_ || !current_.is_valid()) return;
        if (p_time < threshold_) return;
        logged_ = true;

        try {
            const file_info& info = current_->get_info_ref()->info();
            std::string artist = meta_value(info, "artist");
            std::string title = meta_value(info, "title");
            if (title.empty()) title = file_name_of(current_->get_path());
            if (artist.empty()) artist = meta_value(info, "album artist");

            g_log.record(artist, title, current_->get_length(), current_->get_path());
            push_played_track(current_->get_path());
            console::printf("[Song Play History] logged: %s - %s", artist.c_str(), title.c_str());
        } catch (const std::exception& e) {
            console::printf("[Song Play History] failed: %s", e.what());
        }
    }

    void on_playback_stop(play_control::t_stop_reason) override {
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
    metadb_handle_ptr current_;
    bool logged_ = false;
    double threshold_ = 5.0;
};

class initquit_history : public initquit {
public:
    void on_init() override { HistoryLog::ensure_initialized(); }
    void on_quit() override {}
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
        out = "Create or refresh a playlist with your playback history";
        return true;
    }

    GUID get_parent() override { return guid_menu_group; }

    void execute(t_uint32 index, service_ptr_t<service_base>) override {
        PFC_ASSERT(index == 0);
        HistoryLog::ensure_initialized();
        rebuild_history_playlist();
    }
};

}  // namespace

FB2K_SERVICE_FACTORY(play_callback_history);
FB2K_SERVICE_FACTORY(initquit_history);
static mainmenu_commands_factory_t<menu_commands_history> g_menu_commands_history_factory;
