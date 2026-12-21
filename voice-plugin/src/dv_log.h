// dv_log.h -- logging for the plugin: the Aroma log (OSReport) AND the optional SD-card log (AudioBridge's ab_sdlog.h,
// on while <SD>/wiiu/apps/ufin/audiobridge_log.on exists, exactly as for Ufin-BGM).
// The SD log file is OFF unless "Write plugin log" is switched on, and every line is redacted (no IP addresses, only the last
// four digits of Discord ids): people paste logs into bug reports.
// RULE: never pass a token or a request path that carries one to DV_LOG. Server error text goes through dv::redact().
#pragma once
#include <atomic>
#include <cstddef>
#include <string>

namespace dv { namespace logfile {
inline std::atomic<bool>& enabledFlag() { static std::atomic<bool> on{false}; return on; }
inline void setEnabled(bool on) { enabledFlag() = on; }

// "203.0.113.7:2070" -> "x.x.x.x:2070", "1000000000000004295" -> "..4295". Everything else is unchanged.
inline std::string redactLine(const std::string& in) {
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    std::string out;
    out.reserve(in.size());
    size_t i = 0;
    while (i < in.size()) {
        if (!digit(in[i])) { out += in[i++]; continue; }
        size_t e = i;                                      // an IPv4 address: four groups of 1-3 digits
        int groups = 0;
        while (groups < 4) {
            size_t g = e;
            while (g < in.size() && digit(in[g])) g++;
            if (g == e || g - e > 3) break;
            e = g;
            if (++groups == 4) break;
            if (e + 1 < in.size() && in[e] == '.' && digit(in[e + 1])) e++; else break;
        }
        if (groups == 4) { out += "x.x.x.x"; i = e; continue; }
        size_t r = i;
        while (r < in.size() && digit(in[r])) r++;
        if (r - i >= 15) out += ".." + in.substr(r - 4, 4); else out += in.substr(i, r - i);
        i = r;
    }
    return out;
}
}} // namespace dv::logfile

#ifdef __WIIU__
#include <coreinit/debug.h>
#include <coreinit/time.h>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <string>
#include <cstdio>
#include <mutex>
#include "../../audiobridge/core/ab_sdlog.h"
// The plugin's OWN log file, always on, at the root of the SD card. Kept small: when it passes kMaxBytes at boot it starts again.
namespace dv { namespace logfile {
constexpr const char* kPath = "fs:/vol/external01/diiscordu_voice_log.txt";
constexpr long kMaxBytes = 192 * 1024;
inline void write(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
inline void write(const char* fmt, ...) {
    if (!enabledFlag()) return;
    static std::mutex mu;
    static int64_t t0 = 0;
    char line[300];
    const int64_t now = (int64_t)OSTicksToMilliseconds(OSGetTime());
    std::lock_guard<std::mutex> l(mu);
    if (!t0) t0 = now;
    const int head = std::snprintf(line, sizeof(line), "[%7lld] ", (long long)(now - t0));
    if (head < 0) return;
    va_list ap; va_start(ap, fmt);
    std::vsnprintf(line + head, sizeof(line) - (size_t)head - 2, fmt, ap);
    va_end(ap);
    const std::string safe = redactLine(line);
    const size_t n = safe.size();
    FILE* f = std::fopen(kPath, "ab");
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    if (std::ftell(f) < kMaxBytes) { std::fwrite(safe.data(), 1, n, f); std::fputc('\n', f); }
    std::fclose(f);
}
inline void rotate() {                       // once per console boot (plugin load)
    FILE* f = std::fopen(kPath, "rb");
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fclose(f);
    if (size > kMaxBytes / 2) std::remove(kPath);
}
}} // namespace dv::logfile
#define DV_LOG(fmt, ...)                                      \
    do {                                                      \
        OSReport("[dcu-voice] " fmt "\n", ##__VA_ARGS__);      \
        ::dv::logfile::write(fmt, ##__VA_ARGS__);              \
    } while (0)
#else
#include <cstdio>
#define DV_LOG(fmt, ...) do { if (std::getenv("DV_LOG")) std::fprintf(stderr, "[dcu-voice] " fmt "\n", ##__VA_ARGS__); } while (0)
#include <cstdlib>
#endif
