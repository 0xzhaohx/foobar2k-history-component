#include "stdafx.h"

#include "history.h"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <vector>

namespace {

std::filesystem::path config_path() {
    return HistoryLog::data_dir() / "config.ini";
}

std::string format_time_now() {
    time_t tt = std::time(nullptr);
    tm tmv{};
    localtime_s(&tmv, &tt);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmv);
    return buf;
}

// Reads "key=value" from config.ini; returns fallback when missing/unparsable.
double read_config_number(const char* wanted, double fallback) {
    std::ifstream in(config_path(), std::ios::binary);
    if (!in) return fallback;
    std::string line;
    while (std::getline(in, line)) {
        auto pos = line.find('=');
        if (pos == std::string::npos) continue;
        std::string key = line.substr(0, pos);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        if (key != wanted) continue;
        try {
            return std::stod(line.substr(pos + 1));
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

std::string sql_quote(const std::string& s) {    std::string r;
    r.reserve(s.size() + 2);
    for (char c : s) {
        if (c == '\'') r += '\'';
        r += c;
    }
    return r;
}

// Parses the "m:ss" Length shown in the view (or plain seconds) back to whole seconds.
// Returns -1 when the text is empty or unparsable.
int length_to_seconds(const std::string& text) {
    if (text.empty()) return -1;
    try {
        const auto colon = text.find(':');
        if (colon == std::string::npos) return static_cast<int>(std::stod(text));
        return std::stoi(text.substr(0, colon)) * 60 + std::stoi(text.substr(colon + 1));
    } catch (...) {
        return -1;
    }
}

// SQL fragment for a REAL column: the number, or NULL when empty/unparsable.
std::string number_or_null(const std::string& text) {
    if (text.empty()) return "NULL";
    try {
        size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size()) return "NULL";
        return std::to_string(value);
    } catch (...) {
        return "NULL";
    }
}

// Writes play rows to <profile>\song_history\song_history.sqlite using the sqlite3.dll
// that ships with foobar2000 (already loaded in-process, so LoadLibrary just refcounts it).
class sqlite_log {
public:
    using open_v2_fn = int (*)(const char*, void**, int, const char*);
    using close_fn = int (*)(void*);
    using exec_fn = int (*)(void*, const char*, int (*)(void*, int, char**, char**), void*, char**);
    using errmsg_fn = const char* (*)(void*);
    using free_fn = void (*)(void*);
    using prepare_v2_fn = int (*)(void*, const char*, int, void**, const char**);
    using step_fn = int (*)(void*);
    using column_text_fn = const unsigned char* (*)(void*, int);
    using finalize_fn = int (*)(void*);
    using last_insert_rowid_fn = long long (*)(void*);
    using column_count_fn = int (*)(void*);
    using changes_fn = int (*)(void*);

    static sqlite_log& instance() {
        static sqlite_log log;
        return log;
    }

    long long insert(const std::string& started_at, const std::string& artist,
                     const std::string& album, const std::string& title, double duration,
                     const std::string& path) {
        if (!db_) return 0;
        const std::string sql =
            "INSERT INTO play_sessions(path,artist,album,title,duration,started_at) VALUES('" +
            sql_quote(path) + "','" + sql_quote(artist) + "','" + sql_quote(album) + "','" +
            sql_quote(title) + "'," + std::to_string(duration) + ",'" + sql_quote(started_at) + "')";
        char* err = nullptr;
        if (exec_(db_, sql.c_str(), nullptr, nullptr, &err) != 0) {
            console::printf("[Song Play History] sqlite insert failed: %s",
                            err ? err : errmsg_(db_));
            if (err) free_(err);
            return 0;
        }
        return last_insert_rowid_ ? last_insert_rowid_(db_) : 0;
    }

    void finish(long long id, const std::string& ended_at, double played_seconds) {
        if (!db_ || id == 0) return;
        const std::string sql = "UPDATE play_sessions SET ended_at='" + sql_quote(ended_at) +
                                "',played_seconds=" + std::to_string(played_seconds) +
                                " WHERE id=" + std::to_string(id);
        char* err = nullptr;
        if (exec_(db_, sql.c_str(), nullptr, nullptr, &err) != 0) {
            console::printf("[Song Play History] sqlite update failed: %s",
                            err ? err : errmsg_(db_));
            if (err) free_(err);
        }
    }

    std::vector<std::vector<std::string>> query(const std::string& sql) {
        std::vector<std::vector<std::string>> rows;
        if (!db_ || !prepare_v2_ || !step_ || !column_text_ || !finalize_ || !column_count_)
            return rows;
        void* stmt = nullptr;
        if (prepare_v2_(db_, sql.c_str(), -1, &stmt, nullptr) != 0 || !stmt) return rows;
        const int columns = column_count_(stmt);
        constexpr int kRow = 100;
        while (step_(stmt) == kRow) {
            std::vector<std::string> row;
            row.reserve(static_cast<size_t>(columns));
            for (int i = 0; i < columns; ++i) {
                const unsigned char* text = column_text_(stmt, i);
                row.emplace_back(text ? reinterpret_cast<const char*>(text) : "");
            }
            rows.push_back(std::move(row));
        }
        finalize_(stmt);
        return rows;
    }

    // Inserts rows that are not already present (same path + started_at); returns inserted count.
    size_t import_rows(const std::vector<PlaySession>& sessions) {
        if (!db_) return 0;
        size_t inserted = 0;
        exec_(db_, "BEGIN", nullptr, nullptr, nullptr);
        for (const PlaySession& s : sessions) {
            if (s.started_at.empty()) continue;
            const int seconds = length_to_seconds(s.length);
            const std::string duration =
                seconds >= 0 ? std::to_string(seconds) : std::string("NULL");
            const std::string ended =
                s.ended_at.empty() ? std::string("NULL") : "'" + sql_quote(s.ended_at) + "'";
            const std::string sql =
                "INSERT INTO play_sessions(path,artist,album,title,duration,started_at,ended_at,"
                "played_seconds) SELECT '" +
                sql_quote(s.path) + "','" + sql_quote(s.artist) + "','" + sql_quote(s.album) +
                "','" + sql_quote(s.title) + "'," + duration + ",'" + sql_quote(s.started_at) +
                "'," + ended + "," + number_or_null(s.played_seconds) +
                " WHERE NOT EXISTS(SELECT 1 FROM play_sessions WHERE path='" + sql_quote(s.path) +
                "' AND started_at='" + sql_quote(s.started_at) + "')";
            char* err = nullptr;
            if (exec_(db_, sql.c_str(), nullptr, nullptr, &err) != 0) {
                console::printf("[Song Play History] sqlite import failed: %s",
                                err ? err : errmsg_(db_));
                if (err) free_(err);
                continue;
            }
            if (changes_) inserted += static_cast<size_t>(changes_(db_));
        }
        exec_(db_, "COMMIT", nullptr, nullptr, nullptr);
        return inserted;
    }

private:
    sqlite_log() {
        HMODULE mod = LoadLibraryW(L"sqlite3.dll");
        if (!mod) {
            console::printf("[Song Play History] sqlite3.dll not found, sqlite logging disabled");
            return;
        }
        open_v2_ = reinterpret_cast<open_v2_fn>(GetProcAddress(mod, "sqlite3_open_v2"));
        close_ = reinterpret_cast<close_fn>(GetProcAddress(mod, "sqlite3_close"));
        exec_ = reinterpret_cast<exec_fn>(GetProcAddress(mod, "sqlite3_exec"));
        errmsg_ = reinterpret_cast<errmsg_fn>(GetProcAddress(mod, "sqlite3_errmsg"));
        free_ = reinterpret_cast<free_fn>(GetProcAddress(mod, "sqlite3_free"));
        prepare_v2_ = reinterpret_cast<prepare_v2_fn>(GetProcAddress(mod, "sqlite3_prepare_v2"));
        step_ = reinterpret_cast<step_fn>(GetProcAddress(mod, "sqlite3_step"));
        column_text_ = reinterpret_cast<column_text_fn>(GetProcAddress(mod, "sqlite3_column_text"));
        finalize_ = reinterpret_cast<finalize_fn>(GetProcAddress(mod, "sqlite3_finalize"));
        last_insert_rowid_ =
            reinterpret_cast<last_insert_rowid_fn>(GetProcAddress(mod, "sqlite3_last_insert_rowid"));
        column_count_ = reinterpret_cast<column_count_fn>(GetProcAddress(mod, "sqlite3_column_count"));
        changes_ = reinterpret_cast<changes_fn>(GetProcAddress(mod, "sqlite3_changes"));
        if (!open_v2_ || !close_ || !exec_ || !errmsg_ || !free_) {
            console::printf("[Song Play History] sqlite3.dll exports incomplete, sqlite logging disabled");
            return;
        }

        std::error_code ec;
        std::filesystem::create_directories(HistoryLog::data_dir(), ec);
        const std::u8string u8 = (HistoryLog::data_dir() / "song_history.sqlite").u8string();
        const std::string file(u8.begin(), u8.end());
        constexpr int kOpenReadWrite = 0x00000002;
        constexpr int kOpenCreate = 0x00000004;
        void* db = nullptr;
        if (open_v2_(file.c_str(), &db, kOpenReadWrite | kOpenCreate, nullptr) != 0 || !db) {
            console::printf("[Song Play History] sqlite open failed: %s", file.c_str());
            if (db) close_(db);
            return;
        }
        db_ = db;

        char* err = nullptr;
        if (exec_(db_,
                  "CREATE TABLE IF NOT EXISTS play_sessions("
                  "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                  "path TEXT NOT NULL,"
                  "artist TEXT,"
                  "album TEXT,"
                  "title TEXT,"
                  "duration REAL,"
                  "started_at TEXT NOT NULL,"
                  "ended_at TEXT,"
                  "played_seconds REAL);",
                  nullptr, nullptr, &err) != 0) {
            console::printf("[Song Play History] sqlite schema failed: %s",
                            err ? err : errmsg_(db_));
            if (err) free_(err);
            return;
        }

        // Columns added after the first release of this table.
        if (prepare_v2_ && finalize_ && exec_) {
            void* probe = nullptr;
            const bool has_album =
                prepare_v2_(db_, "SELECT album FROM play_sessions LIMIT 1", -1, &probe, nullptr) == 0;
            if (probe) finalize_(probe);
            if (!has_album) {
                char* alter_err = nullptr;
                if (exec_(db_, "ALTER TABLE play_sessions ADD COLUMN album TEXT", nullptr, nullptr,
                          &alter_err) != 0) {
                    console::printf("[Song Play History] sqlite alter failed: %s",
                                    alter_err ? alter_err : errmsg_(db_));
                    if (alter_err) free_(alter_err);
                }
            }
        }

        // One-time carry-over of rows written by the previous plays table.
        bool has_plays = false;
        if (prepare_v2_) {
            void* probe = nullptr;
            if (prepare_v2_(db_, "SELECT 1 FROM plays LIMIT 1", -1, &probe, nullptr) == 0 && probe) {
                has_plays = true;
                if (finalize_) finalize_(probe);
            } else if (probe && finalize_) {
                finalize_(probe);
            }
        }
        if (has_plays) {
            char* move_err = nullptr;
            if (exec_(db_,
                      "INSERT INTO play_sessions(path,artist,title,duration,started_at)"
                      " SELECT path,artist,title,duration,played_at FROM plays"
                      " WHERE NOT EXISTS(SELECT 1 FROM play_sessions s"
                      " WHERE s.path=plays.path AND s.started_at=plays.played_at);",
                      nullptr, nullptr, &move_err) != 0) {
                console::printf("[Song Play History] sqlite legacy copy failed: %s",
                                move_err ? move_err : errmsg_(db_));
                if (move_err) free_(move_err);
            }
        }
        console::printf("[Song Play History] sqlite db=%s", file.c_str());
    }

    ~sqlite_log() {
        if (db_ && close_) close_(db_);
    }

    void* db_ = nullptr;
    open_v2_fn open_v2_ = nullptr;
    close_fn close_ = nullptr;
    exec_fn exec_ = nullptr;
    errmsg_fn errmsg_ = nullptr;
    free_fn free_ = nullptr;
    prepare_v2_fn prepare_v2_ = nullptr;
    step_fn step_ = nullptr;
    column_text_fn column_text_ = nullptr;
    finalize_fn finalize_ = nullptr;
    last_insert_rowid_fn last_insert_rowid_ = nullptr;
    column_count_fn column_count_ = nullptr;
    changes_fn changes_ = nullptr;
};

}  // namespace

std::filesystem::path HistoryLog::data_dir() {
    // core_api::get_profile_path() returns a file:// URL in fb2k 2.x
    pfc::string8 p(filesystem::g_get_native_path(core_api::get_profile_path()));
    p.add_filename("song_history");
    return std::filesystem::u8path(p.get_ptr());
}

double HistoryLog::min_play_seconds() {
    return read_config_number("min_play_seconds", 5.0);
}

std::vector<PlaySession> HistoryLog::recent_sessions(size_t limit) {
    std::vector<PlaySession> out;
    const auto rows = sqlite_log::instance().query(
        "SELECT started_at,IFNULL(ended_at,''),IFNULL(played_seconds,''),"
        "CASE WHEN duration IS NULL THEN '' ELSE"
        " printf('%d:%02d',CAST(duration/60 AS INTEGER),CAST(duration AS INTEGER)%60) END,"
        "IFNULL(artist,''),IFNULL(album,''),IFNULL(title,''),IFNULL(path,'')"
        " FROM play_sessions ORDER BY id DESC LIMIT " +
        std::to_string(limit));
    out.reserve(rows.size());
    for (const auto& row : rows) {
        if (row.size() < 8) continue;
        PlaySession s;
        s.started_at = row[0];
        s.ended_at = row[1];
        s.played_seconds = row[2];
        s.length = row[3];
        s.artist = row[4];
        s.album = row[5];
        s.title = row[6];
        s.path = row[7];
        out.push_back(std::move(s));
    }
    return out;
}

std::string HistoryLog::now() {
    return format_time_now();
}

void HistoryLog::ensure_initialized() {
    std::error_code ec;
    const auto dir = data_dir();
    std::filesystem::create_directories(dir, ec);
    console::printf("[Song Play History] profile=%s", core_api::get_profile_path());
    console::printf("[Song Play History] data dir=%s", dir.string().c_str());
    if (ec) console::printf("[Song Play History] mkdir failed: %s", ec.message().c_str());
    if (!std::filesystem::exists(config_path(), ec)) {
        std::ofstream out(config_path(), std::ios::binary);
        if (out) {
            out << "# Song Play History config\n"
                << "# min_play_seconds: a track is logged once it has been played this long\n"
                << "min_play_seconds=5\n";
        }
    }
}

long long HistoryLog::record(const std::string& started_at, const std::string& artist,
                             const std::string& album, const std::string& title, double duration,
                             const std::string& path) const {
    std::error_code ec;
    std::filesystem::create_directories(data_dir(), ec);
    return sqlite_log::instance().insert(started_at, artist, album, title, duration, path);
}

void HistoryLog::finish(long long id, double played_seconds) {
    sqlite_log::instance().finish(id, now(), played_seconds);
}

size_t HistoryLog::import_sessions(const std::vector<PlaySession>& sessions) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir(), ec);
    return sqlite_log::instance().import_rows(sessions);
}
