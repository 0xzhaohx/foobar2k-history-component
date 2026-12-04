#include "stdafx.h"

#include "history.h"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

constexpr size_t kDefaultMaxRecords = 1000;

std::filesystem::path config_path() {
    return HistoryLog::data_dir() / "config.ini";
}

std::string sanitize(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s) r += (c == '\t' || c == '\r' || c == '\n') ? ' ' : c;
    return r;
}

std::string format_time_now() {
    time_t tt = std::time(nullptr);
    tm tmv{};
    localtime_s(&tmv, &tt);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmv);
    return buf;
}

std::string month_name() {
    time_t tt = std::time(nullptr);
    tm tmv{};
    localtime_s(&tmv, &tt);
    char buf[16];
    strftime(buf, sizeof(buf), "%Y-%m", &tmv);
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

// Counts non-comment lines; each file is capped, so this stays cheap.
size_t data_line_count(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return 0;
    size_t n = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line[0] != '#') ++n;
    }
    return n;
}

std::string sql_quote(const std::string& s) {
    std::string r;
    r.reserve(s.size() + 2);
    for (char c : s) {
        if (c == '\'') r += '\'';
        r += c;
    }
    return r;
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

    static sqlite_log& instance() {
        static sqlite_log log;
        return log;
    }

    void append(const std::string& played_at, const std::string& artist, const std::string& title,
                double duration, const std::string& path) {
        if (!db_) return;
        const std::string sql = "INSERT INTO plays(played_at,artist,title,duration,path) VALUES('" +
                                sql_quote(played_at) + "','" + sql_quote(artist) + "','" +
                                sql_quote(title) + "'," + std::to_string(duration) + ",'" +
                                sql_quote(path) + "')";
        char* err = nullptr;
        if (exec_(db_, sql.c_str(), nullptr, nullptr, &err) != 0) {
            console::printf("[Song Play History] sqlite insert failed: %s",
                            err ? err : errmsg_(db_));
            if (err) free_(err);
        }
    }

    std::vector<std::string> recent_paths(size_t limit) {
        std::vector<std::string> out;
        if (!db_ || !prepare_v2_ || !step_ || !column_text_ || !finalize_) return out;
        const std::string sql =
            "SELECT path FROM plays GROUP BY path ORDER BY MAX(played_at) DESC LIMIT " +
            std::to_string(limit);
        void* stmt = nullptr;
        if (prepare_v2_(db_, sql.c_str(), -1, &stmt, nullptr) != 0 || !stmt) return out;
        constexpr int kRow = 100;
        while (step_(stmt) == kRow) {
            const unsigned char* text = column_text_(stmt, 0);
            if (text) out.emplace_back(reinterpret_cast<const char*>(text));
        }
        finalize_(stmt);
        return out;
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
                  "CREATE TABLE IF NOT EXISTS plays("
                  "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                  "played_at TEXT NOT NULL,"
                  "artist TEXT,"
                  "title TEXT,"
                  "duration REAL,"
                  "path TEXT);"
                  "CREATE INDEX IF NOT EXISTS plays_played_at ON plays(played_at);",
                  nullptr, nullptr, &err) != 0) {
            console::printf("[Song Play History] sqlite schema failed: %s",
                            err ? err : errmsg_(db_));
            if (err) free_(err);
            return;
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

std::vector<std::string> HistoryLog::recent_paths(size_t limit) {
    return sqlite_log::instance().recent_paths(limit);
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
            out << "# Song History config\n"
                << "# min_play_seconds: a track is logged once it has been played this long\n"
                << "min_play_seconds=5\n"
                << "# max_records_per_file: start a new file after this many records\n"
                << "max_records_per_file=1000\n";
        }
    }
}

void HistoryLog::record(const std::string& artist, const std::string& title, double duration,
                        const std::string& path) const {
    std::error_code ec;
    std::filesystem::create_directories(data_dir(), ec);

    const double max_cfg = read_config_number("max_records_per_file", static_cast<double>(kDefaultMaxRecords));
    const size_t max_records = max_cfg > 0 ? static_cast<size_t>(max_cfg) : kDefaultMaxRecords;

    // Pick the current file of this month: YYYY-MM.txt, then YYYY-MM-2.txt, YYYY-MM-3.txt, ...
    const std::string base = month_name();
    std::filesystem::path target;
    for (int index = 1;; ++index) {
        std::filesystem::path candidate =
            data_dir() / (index == 1 ? base + ".txt" : base + "-" + std::to_string(index) + ".txt");
        if (!std::filesystem::exists(candidate, ec)) {
            target = candidate;
            break;
        }
        if (data_line_count(candidate) < max_records) {
            target = candidate;
            break;
        }
    }

    const bool is_new = !std::filesystem::exists(target, ec);
    std::ofstream out(target, std::ios::binary | std::ios::app);
    if (!out) {
        console::printf("[Song Play History] open failed: %s", target.string().c_str());
    } else {
        if (is_new) {
            out << "# time\tartist\ttitle\tlength_sec\tpath\n";
        }
        out << format_time_now() << '\t' << sanitize(artist) << '\t' << sanitize(title) << '\t'
            << duration << '\t' << sanitize(path) << '\n';
    }

    sqlite_log::instance().append(format_time_now(), artist, title, duration, path);
}
