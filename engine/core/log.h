#pragma once

#include "core/worker.h"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <ctime>
#include <cstdio>
#include <mutex>
#include <string>

#if defined(__ANDROID__)
#include <android/log.h>
#include <unistd.h>
#endif

namespace warlok::log {

enum class Level { Verbose, Info, Warning, Error };

inline std::mutex& log_mutex() {
    static std::mutex m;
    return m;
}

inline FILE*& log_file() {
    static FILE* f = nullptr;
    return f;
}

inline void set_file(FILE* f) {
    std::lock_guard<std::mutex> lock(log_mutex());
    log_file() = f;
}

inline bool set_file(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::lock_guard<std::mutex> lock(log_mutex());
    if (log_file()) std::fclose(log_file());
    log_file() = f;
    return true;
}

inline void write(Level level, const char* category, const char* fmt, ...) {
    const char* tag = "LOG";
    switch (level) {
        case Level::Verbose: tag = "VRB"; break;
        case Level::Info:    tag = "LOG"; break;
        case Level::Warning: tag = "WRN"; break;
        case Level::Error:   tag = "ERR"; break;
    }

    char buf[4096];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    std::lock_guard<std::mutex> lock(log_mutex());
#if defined(__ANDROID__)
    int prio = ANDROID_LOG_INFO;
    if (level == Level::Verbose) prio = ANDROID_LOG_DEBUG;
    else if (level == Level::Warning) prio = ANDROID_LOG_WARN;
    else if (level == Level::Error) prio = ANDROID_LOG_ERROR;
    __android_log_print(prio, "WarlokXR", "[%s] %s", category, buf);
#else
    FILE* out = (level == Level::Error) ? stderr : stdout;
    std::fprintf(out, "[%s][%s] %s\n", tag, category, buf);
#endif
    if (FILE* f = log_file()) {
        // Wall-clock stamps, so a playtest's notes line up with the log.
        const auto now = std::chrono::system_clock::now();
        const std::time_t tt = std::chrono::system_clock::to_time_t(now);
        const int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
        std::tm tmv{};
#if defined(_WIN32)
        localtime_s(&tmv, &tt);
#else
        localtime_r(&tt, &tmv);
#endif
        std::fprintf(f, "%02d:%02d:%02d.%03d [%s][%s] %s\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms, tag, category, buf);
        std::fflush(f);
#if defined(__ANDROID__)
        // A pull from the host (pico-cli files pull) read a stale file on the PICO and its emulator: sync it to storage at most
        // once a second, so the log on the device is current without a write to storage per line. The sync itself runs on
        // the app's file-writing thread (core/worker.h), not here: on the frame thread it stalled a frame (E16). Until that
        // thread is started, and after it stops, post() runs it in place as before.
        static std::chrono::steady_clock::time_point last_sync{};
        const auto mono = std::chrono::steady_clock::now();
        if (mono - last_sync > std::chrono::seconds(1)) {
            last_sync = mono;
            const int fd = fileno(f);
            core::io_worker().post([fd] { fsync(fd); });
        }
#endif
    }
}

// Loads that blocked the frame thread once the game was up (docs/XR_PORT_AUDIT.md E4, E8): each is one
// "WARLOK_LOAD late: <what> <ms>" line (WARLOK_LOG_LATE_LOAD), counted here. A normal run has none.
inline std::atomic<int>& late_load_count() {
    static std::atomic<int> n{0};
    return n;
}

} // namespace warlok::log

#define WARLOK_LOG_LATE_LOAD(fmt, ...) \
    (::warlok::log::late_load_count().fetch_add(1), \
     ::warlok::log::write(::warlok::log::Level::Warning, "WarlokXR", "WARLOK_LOAD late: " fmt, ##__VA_ARGS__))
#define WARLOK_LOG_INFO(fmt, ...)  ::warlok::log::write(::warlok::log::Level::Info,    "WarlokXR", fmt, ##__VA_ARGS__)
#define WARLOK_LOG_WARN(fmt, ...)  ::warlok::log::write(::warlok::log::Level::Warning, "WarlokXR", fmt, ##__VA_ARGS__)
#define WARLOK_LOG_ERROR(fmt, ...) ::warlok::log::write(::warlok::log::Level::Error,   "WarlokXR", fmt, ##__VA_ARGS__)
#define WARLOK_LOG_CAT(cat, fmt, ...) ::warlok::log::write(::warlok::log::Level::Info, cat, fmt, ##__VA_ARGS__)
