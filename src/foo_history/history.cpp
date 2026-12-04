#include "stdafx.h"

#include "history.h"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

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

void HistoryLog::ensure_initialized() {
    std::error_code ec;
    const auto dir = data_dir();
    std::filesystem::create_directories(dir, ec);
    console::printf("[Song History] profile=%s", core_api::get_profile_path());
    console::printf("[Song History] data dir=%s", dir.string().c_str());
    if (ec) console::printf("[Song History] mkdir failed: %s", ec.message().c_str());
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
        console::printf("[Song History] open failed: %s", target.string().c_str());
        return;
    }
    if (is_new) {
        out << "# time\tartist\ttitle\tlength_sec\tpath\n";
    }
    out << format_time_now() << '\t' << sanitize(artist) << '\t' << sanitize(title) << '\t'
        << duration << '\t' << sanitize(path) << '\n';
}
