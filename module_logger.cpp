
// file: module_logger.cpp
//
// MIT License
// Copyright (c) 2026 Open EDA Framework
// SPDX-License-Identifier: MIT
// See LICENSE.txt file for full license text
//
// module_logger.cpp
//   Append to latest numbered log; increment if >= MAX_LINES)
//   Purpose:  Usage logging with numbered files; no loss on concurrency
//   Build:    g++ -std=c++20 -Wall -Wextra -O2 -o module-logger module_logger.cpp
//   Features: Directory scan for max suffix; optional size-based count skip

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>
#include <unistd.h>      // getpid (unused here, but for future temp if needed)
#include <sys/stat.h>    // stat for size check

namespace fs = std::filesystem;
using namespace std::literals;

constexpr const char* DEFAULT_LOG_DIR  = "/hardcoded/path/to";
constexpr const char* LOG_PREFIX       = "module_use.";
constexpr const char* LOG_SUFFIX       = ".log";
constexpr const int   MAX_LINES        = 1000;
constexpr const char  SEP              = ':';
constexpr const std::uintmax_t SIZE_SKIP_THRESHOLD = 10240;  // ~10KB; tune for ~100 bytes/line


static std::optional<std::string> timestamp() {
    auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    auto days = std::chrono::floor<std::chrono::days>(now);
    auto ymd  = std::chrono::year_month_day{days};
    auto tod  = std::chrono::hh_mm_ss{now - days};

    char buf[16];
    if (std::snprintf(buf, sizeof(buf), "%04d%02u%02u_%02u%02u%02u",
                      static_cast<int>(ymd.year()),
                      static_cast<unsigned>(ymd.month()),
                      static_cast<unsigned>(ymd.day()),
                      static_cast<unsigned>(tod.hours().count()),
                      static_cast<unsigned>(tod.minutes().count()),
                      static_cast<unsigned>(tod.seconds().count())) != 15) {
        return std::nullopt;
    }
    return buf;
}


static int find_max_log_index(const fs::path& dir) {
    std::regex pattern(std::string(LOG_PREFIX) + R"(\d+)" + LOG_SUFFIX);
    int max_idx = 0;
    std::error_code ec;

    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec || !entry.is_regular_file()) continue;

        std::string fname = entry.path().filename().string();
        std::smatch match;
        if (std::regex_match(fname, match, pattern)) {
            int idx = std::stoi(fname.substr(strlen(LOG_PREFIX), fname.find(LOG_SUFFIX) - strlen(LOG_PREFIX)));
            if (idx > max_idx) max_idx = idx;
        }
    }
    return max_idx;
}

static std::uintmax_t line_count(const fs::path& p) {
    std::ifstream in{p};
    if (!in) return 0;
    return std::count(std::istreambuf_iterator<char>{in}, {}, '\n');
}

static bool should_increment(const fs::path& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return true;  // non-existent → increment (but caller handles create)

    if (static_cast<std::uintmax_t>(st.st_size) < SIZE_SKIP_THRESHOLD) return false;

    return line_count(path) >= MAX_LINES;
}

static bool append(const fs::path& path, std::string_view line) {
    std::ofstream ofs{path, std::ios::app | std::ios::binary};
    if (!ofs) return false;
    ofs << line << '\n';
    ofs.flush();  // Kernel push; fsync(ofs.native_handle()) for strict durability (NFS-costly)
    return ofs.good();
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " modulefile:$USER:$HOST:$etc\n";
        return 2;
    }

    std::string_view input{argv[1]};
    if (input.empty()) return 1;

    auto ts = timestamp();
    if (!ts) {
        std::cerr << "Timestamp failed\n";
        return 1;
    }

    std::string record{input};
    record += SEP;
    record += *ts;

    const char* dir_env = std::getenv("MODULE_LOG_DIR");
    fs::path log_dir   = dir_env ? dir_env : DEFAULT_LOG_DIR;

    std::error_code ec;
    fs::create_directories(log_dir, ec);
    if (ec) {
        std::cerr << "Log dir create failed: " << ec.message() << '\n';
        return 1;
    }

    int current_idx = find_max_log_index(log_dir);
    fs::path log_path = log_dir / (std::string(LOG_PREFIX) + std::to_string(current_idx) + LOG_SUFFIX);

    if (fs::exists(log_path) && should_increment(log_path)) {
        ++current_idx;
        log_path = log_dir / (std::string(LOG_PREFIX) + std::to_string(current_idx) + LOG_SUFFIX);
    }

    if (!append(log_path, record)) {
        std::cerr << "Append failed\n";
        return 1;
    }

    return 0;
}

