#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct PlaySession {
    std::string started_at;
    std::string ended_at;
    std::string played_seconds;
    std::string length;
    std::string artist;
    std::string album;
    std::string title;
    std::string path;
};

class HistoryLog {
public:
    // Inserts one play row (started_at filled, end filled later); returns the row id, 0 on failure.
    long long record(const std::string& started_at, const std::string& artist,
                     const std::string& album, const std::string& title, double duration,
                     const std::string& path) const;

    // Fills ended_at and played_seconds of a row created by record().
    static void finish(long long id, double played_seconds);

    // Current local time as "YYYY-MM-DD HH:MM:SS".
    static std::string now();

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

    // Most recent play rows, newest first, for display.
    static std::vector<PlaySession> recent_sessions(size_t limit);
};
