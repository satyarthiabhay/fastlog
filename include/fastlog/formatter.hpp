// fastlog - log levels and the pattern formatter (runs on the backend thread only).
// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <utility>

namespace fastlog {

enum class Level : std::uint8_t { Trace = 0, Debug, Info, Warn, Error, Fatal, Off };

inline const char* level_name(Level l) noexcept {
    static constexpr const char* names[] = {"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", "OFF"};
    return names[static_cast<unsigned>(l)];
}

// A fully decoded log record, ready to be formatted.
struct Entry {
    std::int64_t wall_ns;      // nanoseconds since the Unix epoch
    std::uint64_t ticks;       // raw timestamp counter (used for cross-thread ordering)
    std::string_view logger;   // logger name
    std::uint32_t thread_id;   // small sequential id (1,2,3...) assigned per logging thread
    Level level;
    std::string message;       // already formatted user message
};

// Pattern specifiers:
//   %D  date+time "YYYY-MM-DD HH:MM:SS.nnnnnnnnn" (UTC)     %l  level
//   %n  logger name                                          %t  thread id
//   %v  message                                              %%  literal '%'
class PatternFormatter {
public:
    explicit PatternFormatter(std::string pattern = "[%D] [%l] [%n] [%t] %v")
        : pattern_(std::move(pattern)) {}

    void format(const Entry& e, std::string& out) {
        for (std::size_t i = 0; i < pattern_.size(); ++i) {
            const char c = pattern_[i];
            if (c != '%' || i + 1 == pattern_.size()) {
                out += c;
                continue;
            }
            switch (pattern_[++i]) {
                case 'D': append_time(e.wall_ns, out); break;
                case 'l': out += level_name(e.level); break;
                case 'n': out.append(e.logger.data(), e.logger.size()); break;
                case 't': out += std::to_string(e.thread_id); break;
                case 'v': out += e.message; break;
                case '%': out += '%'; break;
                default: out += '%'; out += pattern_[i]; break;
            }
        }
        out += '\n';
    }

private:
    void append_time(std::int64_t wall_ns, std::string& out) {
        const std::int64_t sec = wall_ns / 1'000'000'000;
        std::int64_t ns = wall_ns % 1'000'000'000;
        if (ns < 0) ns += 1'000'000'000;
        if (sec != cached_sec_) {  // strftime only once per second
            std::time_t t = static_cast<std::time_t>(sec);
            std::tm tm{};
#ifdef _WIN32
            gmtime_s(&tm, &t);
#else
            gmtime_r(&t, &tm);
#endif
            char buf[32];
            const std::size_t n = std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
            cached_time_.assign(buf, n);
            cached_sec_ = sec;
        }
        out += cached_time_;
        char frac[12];
        std::snprintf(frac, sizeof frac, ".%09lld", static_cast<long long>(ns));
        out += frac;
    }

    std::string pattern_;
    std::int64_t cached_sec_{-1};
    std::string cached_time_;
};

}  // namespace fastlog
