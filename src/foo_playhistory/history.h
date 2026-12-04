#pragma once

#include <filesystem>
#include <string>
#include <vector>

class HistoryLog {
public:
    // Appends one play event to the sqlite database.
    void record(const std::string& artist, const std::string& title, double duration, const std::string& path) const;

    // Reads min_play_seconds from config.ini; defaults to 5.0.
    static double min_play_seconds();

    // <profile>\song_history
    static std::filesystem::path data_dir();

    // Creates song_history folder and default config.ini if missing.
    static void ensure_initialized();

    // Playlist name from config.ini; defaults to "History Playlist".
    static std::string playlist_name();

    // Paths of the most recent plays, newest first, one entry per play (duplicates kept).
    static std::vector<std::string> recent_plays(size_t limit);
};
