// fastlog - low-latency asynchronous logging.
//
//   caller thread                                         backend thread
//   -------------                                         --------------
//   level check (1 relaxed load)
//   rdtsc timestamp
//   copy raw args into this thread's SPSC ring  ------->  pop records from every thread's ring
//   one release store                                     decode + format + merge by timestamp
//                                                         write to sinks (file / console / ...)
//
// The hot path never takes a lock, never allocates and never formats text.
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(__linux__)
#  include <pthread.h>
#  include <sched.h>
#endif

#include "clock.hpp"
#include "formatter.hpp"
#include "ring_buffer.hpp"
#include "sinks.hpp"

#if defined(__GNUC__) || defined(__clang__)
#  define FASTLOG_UNLIKELY(x) __builtin_expect(!!(x), 0)
#  define FASTLOG_NOINLINE __attribute__((noinline))
#else
#  define FASTLOG_UNLIKELY(x) (x)
#  define FASTLOG_NOINLINE __declspec(noinline)
#endif

namespace fastlog {

// What to do when a thread's ring buffer is full.
enum class FullPolicy {
    Drop,   // never block the caller; count the drop (HFT default)
    Block   // spin until the backend frees space (never lose a message)
};

struct Options {
    /** Per-thread ring capacity in bytes. */
    std::size_t queue_bytes = 1u << 20;       // per-thread ring size (rounded up to power of 2)
    /** Ring-full policy. Drop preserves caller latency; Block waits for room. */
    FullPolicy full_policy = FullPolicy::Drop;
    /** Backend CPU for Linux pinning; -1 disables pinning. */
    int backend_cpu = -1;                     // pin backend thread to this core (Linux), -1 = no pinning
    /** Busy-poll the backend instead of yielding/sleeping. */
    bool spin = false;                        // true: backend busy-polls (lowest latency, burns a core)
};

class Logger;

namespace detail {

// ------------------------------------------------------------------ argument encoding
template <class T> using D = std::decay_t<T>;

template <class T>
concept Arith = std::is_arithmetic_v<D<T>>;
template <class T>
concept StrLike = !std::is_arithmetic_v<D<T>> && std::is_convertible_v<const D<T>&, std::string_view>;
template <class T>
concept Encodable = Arith<T> || StrLike<T>;

template <Arith T> constexpr std::size_t arg_size(const T&) noexcept { return sizeof(D<T>); }
template <StrLike T> std::size_t arg_size(const T& v) noexcept { return 4 + std::string_view(v).size(); }

template <Arith T> void write_arg(std::byte*& p, const T& v) noexcept {
    const D<T> x = v;
    std::memcpy(p, &x, sizeof x);
    p += sizeof x;
}
template <StrLike T> void write_arg(std::byte*& p, const T& v) noexcept {
    const std::string_view s(v);
    const auto n = static_cast<std::uint32_t>(s.size());
    std::memcpy(p, &n, 4);
    std::memcpy(p + 4, s.data(), n);
    p += 4 + n;
}

// Backend side: read one argument back and append its text form.
template <class T> void read_append(const std::byte*& p, std::string& out) {
    using U = D<T>;
    if constexpr (StrLike<T>) {
        std::uint32_t n;
        std::memcpy(&n, p, 4);
        out.append(reinterpret_cast<const char*>(p + 4), n);
        p += 4 + n;
    } else {
        U v;
        std::memcpy(&v, p, sizeof v);
        p += sizeof v;
        if constexpr (std::is_same_v<U, bool>) out += v ? "true" : "false";
        else if constexpr (std::is_same_v<U, char>) out += v;
        else {
            char buf[64];
            const auto r = std::to_chars(buf, buf + sizeof buf, v);
            out.append(buf, r.ptr);
        }
    }
}

using DecodeFn = void (*)(const std::byte* payload, const char* fmt, std::string& out);

// Instantiated once per distinct argument-type list; its address is stored in each record.
// Supports "{}" and "{:...}" placeholders, "{{" and "}}" escapes.
template <class... Args>
void decode([[maybe_unused]] const std::byte* p, const char* fmt, std::string& out) {
    const char* f = fmt;
    auto next_placeholder = [&](std::string_view& spec) -> bool {
        while (*f) {
            if (f[0] == '{' && f[1] == '{') { out += '{'; f += 2; continue; }
            if (f[0] == '}' && f[1] == '}') { out += '}'; f += 2; continue; }
            if (f[0] == '{' && f[1] == '}') {
                spec = {};
                f += 2;
                return true;
            }
            if (f[0] == '{') {
                const char* end = std::strchr(f + 1, '}');
                if (end) {
                    spec = std::string_view(f + 1, static_cast<std::size_t>(end - f - 1));
                    if (!spec.empty() && spec.front() == ':') spec.remove_prefix(1);
                    f = end + 1;
                    return true;
                }
            }
            if (f[0] == '{' && f[1] == '{') { out += '{'; f += 2; continue; }
            if (f[0] == '}' && f[1] == '}') { out += '}'; f += 2; continue; }
            out += *f++;
        }
        return false;
    };
    std::string_view spec;
    if constexpr (sizeof...(Args) > 0) {
        ((next_placeholder(spec) ? [&] {
            using U = D<Args>;
            char tmp[128];
            if constexpr (StrLike<Args>) {
                std::uint32_t n;
                std::memcpy(&n, p, 4);
                const std::string_view s(reinterpret_cast<const char*>(p + 4), n);
                p += 4 + n;
                std::size_t width = 0;
                if (!spec.empty() && spec.front() == '>') {
                    for (char c : spec.substr(1)) {
                        if (c >= '0' && c <= '9') width = width * 10 + static_cast<std::size_t>(c - '0');
                        else break;
                    }
                }
                if (width > s.size()) {
                    for (std::size_t i = s.size(); i < width; ++i) out += ' ';
                }
                out.append(s);
            } else {
                U v;
                std::memcpy(&v, p, sizeof v);
                p += sizeof v;
                if constexpr (std::is_same_v<U, bool>) {
                    out += v ? "true" : "false";
                } else if constexpr (std::is_same_v<U, char>) {
                    out += v;
                } else if constexpr (std::is_floating_point_v<U>) {
                    std::to_chars_result r;
                    if (!spec.empty() && spec.front() == '.') {
                        int precision = 6;
                        if (spec.size() > 1) {
                            precision = 0;
                            for (char c : spec.substr(1)) {
                                if (c >= '0' && c <= '9') precision = precision * 10 + (c - '0');
                                else break;
                            }
                        }
                        r = std::to_chars(tmp, tmp + sizeof tmp, v, std::chars_format::fixed, precision);
                    } else {
                        r = std::to_chars(tmp, tmp + sizeof tmp, v);
                    }
                    if (r.ec == std::errc{}) out.append(tmp, r.ptr);
                    else out += "bad_float";
                } else if constexpr (std::is_integral_v<U> && !std::is_same_v<U, bool>) {
                    int base = 10;
                    if (spec == "x") base = 16;
                    const auto r = std::to_chars(tmp, tmp + sizeof tmp, v, base);
                    if (r.ec == std::errc{}) {
                        std::string_view digits(tmp, r.ptr);
                        bool zero_padded = spec.size() >= 2 && spec[0] == '0';
                        std::size_t width = 0;
                        if (zero_padded) {
                            for (char c : spec) if (c >= '0' && c <= '9') width = width * 10 + static_cast<std::size_t>(c - '0');
                        } else if (!spec.empty() && spec[0] == '>') {
                            width = 0;
                            for (char c : spec.substr(1)) {
                                if (c >= '0' && c <= '9') width = width * 10 + static_cast<std::size_t>(c - '0');
                                else break;
                            }
                        }
                        if (width > digits.size()) {
                            const char fill = zero_padded ? '0' : ' ';
                            for (std::size_t i = digits.size(); i < width; ++i) out += fill;
                            out.append(digits);
                        } else {
                            out.append(digits);
                        }
                    }
                }
            }
        }() : void()), ...);
    }
    while (*f) {
        if (f[0] == '{' && f[1] == '{') { out += '{'; f += 2; continue; }
        if (f[0] == '}' && f[1] == '}') { out += '}'; f += 2; continue; }
        if (f[0] == '{') {
            const char* end = std::strchr(f + 1, '}');
            if (end) { f = end + 1; continue; }
        }
        out += *f++;
    }
}

// ------------------------------------------------------------------ per-thread queue
struct RecordHeader {
    std::uint64_t ticks;
    Logger* logger;
    const char* fmt;
    DecodeFn decode;
    std::uint32_t tid;
    std::uint8_t level;
    std::uint8_t reserved[3];
};
static_assert(sizeof(RecordHeader) % 8 == 0, "payload must stay 8-byte aligned");

inline std::atomic<std::uint64_t> g_dropped{0};

struct ThreadQueue {
    ThreadQueue(std::size_t bytes, FullPolicy p, std::uint32_t id) : q(bytes), policy(p), tid(id) {}
    SpscByteQueue q;
    const FullPolicy policy;
    const std::uint32_t tid;
    std::atomic<bool> closed{false};  // set when the owning thread exits
};

inline Options& options_storage() {
    static Options o;
    return o;
}
inline std::atomic<bool>& backend_started() {
    static std::atomic<bool> s{false};
    return s;
}

inline ThreadQueue& local_queue();  // defined below

template <class... Args>
inline void enqueue(Logger* lg, Level lvl, const char* fmt, const Args&... args) {
    const std::uint64_t t = now_ticks();
    ThreadQueue& tq = local_queue();
    const std::size_t total = sizeof(RecordHeader) + (std::size_t{0} + ... + arg_size(args));

    std::byte* p;
    while ((p = tq.q.try_reserve(total)) == nullptr) {
        if (tq.policy == FullPolicy::Drop) {
            g_dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        cpu_relax();
    }
    const RecordHeader h{t, lg, fmt, &decode<Args...>, tq.tid,
                         static_cast<std::uint8_t>(lvl), {}};
    std::memcpy(p, &h, sizeof h);
    [[maybe_unused]] std::byte* a = p + sizeof h;
    (write_arg(a, args), ...);
    tq.q.commit();  // publish (release store)
}

}  // namespace detail

// ====================================================================== Logger
class Logger {
public:
    explicit Logger(std::string name) : name_(std::move(name)) {}
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    const std::string& name() const noexcept { return name_; }
    Level level() const noexcept { return level_.load(std::memory_order_relaxed); }
    void set_level(Level l) noexcept { level_.store(l, std::memory_order_relaxed); }

    void add_sink(std::shared_ptr<Sink> s) {
        std::lock_guard<std::mutex> g(mu_);
        sinks_.push_back(std::move(s));
    }
    void clear_sinks() {
        std::lock_guard<std::mutex> g(mu_);
        sinks_.clear();
    }
    void set_pattern(std::string pattern) {
        std::lock_guard<std::mutex> g(mu_);
        fmt_ = PatternFormatter(std::move(pattern));
    }

    // `fmt` must outlive backend consumption; string literals are the intended safe use.
    template <std::size_t N, class... Args>
    void log(Level lvl, const char (&fmt)[N], const Args&... args) {
        static_assert((detail::Encodable<Args> && ...),
                      "fastlog: unsupported argument type (use arithmetic types or strings)");
        if (lvl < level_.load(std::memory_order_relaxed)) return;
        detail::enqueue(this, lvl, fmt, args...);
    }

    template <std::size_t N, class... A> void trace(const char (&f)[N], const A&... a) { log(Level::Trace, f, a...); }
    template <std::size_t N, class... A> void debug(const char (&f)[N], const A&... a) { log(Level::Debug, f, a...); }
    template <std::size_t N, class... A> void info(const char (&f)[N], const A&... a) { log(Level::Info, f, a...); }
    template <std::size_t N, class... A> void warn(const char (&f)[N], const A&... a) { log(Level::Warn, f, a...); }
    template <std::size_t N, class... A> void error(const char (&f)[N], const A&... a) { log(Level::Error, f, a...); }
    template <std::size_t N, class... A> void fatal(const char (&f)[N], const A&... a) { log(Level::Fatal, f, a...); }

    // ---- used by the backend thread ----
    void dispatch(const Entry& e, std::string& scratch) {
        std::lock_guard<std::mutex> g(mu_);
        scratch.clear();
        fmt_.format(e, scratch);
        for (auto& s : sinks_) s->write(scratch);
    }
    void flush_sinks() {
        std::lock_guard<std::mutex> g(mu_);
        for (auto& s : sinks_) s->flush();
    }

private:
    const std::string name_;
    std::atomic<Level> level_{Level::Info};
    std::mutex mu_;  // guards sinks_/fmt_ (touched by the backend and by configuration calls only)
    std::vector<std::shared_ptr<Sink>> sinks_;
    PatternFormatter fmt_;
};

// ====================================================================== Registry
class Registry {
public:
    static Registry& instance() {
        static Registry r;
        return r;
    }
    Logger& get(const std::string& name) {
        std::lock_guard<std::mutex> g(mu_);
        auto it = loggers_.find(name);
        if (it == loggers_.end()) {
            auto lg = std::make_unique<Logger>(name);
            lg->add_sink(console_);
            it = loggers_.emplace(name, std::move(lg)).first;
        }
        return *it->second;
    }
    template <class F> void for_each(F&& f) {
        std::lock_guard<std::mutex> g(mu_);
        for (auto& kv : loggers_) f(*kv.second);
    }

private:
    Registry() : console_(std::make_shared<ConsoleSink>()) {}
    std::mutex mu_;
    std::shared_ptr<ConsoleSink> console_;
    std::unordered_map<std::string, std::unique_ptr<Logger>> loggers_;
};

// ====================================================================== Backend
class Backend {
public:
    static Backend& instance() {
        static Backend b(detail::options_storage());
        return b;
    }

    std::shared_ptr<detail::ThreadQueue> register_thread() {
        std::lock_guard<std::mutex> g(mu_);
        auto q = std::make_shared<detail::ThreadQueue>(opts_.queue_bytes, opts_.full_policy, ++next_tid_);
        pending_.push_back(q);
        has_pending_.store(true, std::memory_order_release);
        return q;
    }

    // Block until everything logged before this call has reached the sinks (and been flushed).
    // Returns false on timeout.
    bool flush(std::chrono::milliseconds timeout = std::chrono::milliseconds::max()) {
        if (!running_.load(std::memory_order_acquire)) return true;
        const std::uint64_t target = flush_req_.fetch_add(1, std::memory_order_acq_rel) + 1;
        const auto deadline = timeout == std::chrono::milliseconds::max()
                                  ? std::chrono::steady_clock::time_point::max()
                                  : std::chrono::steady_clock::now() + timeout;
        while (flush_done_.load(std::memory_order_acquire) < target) {
            if (!running_.load(std::memory_order_acquire)) return true;
            if (std::chrono::steady_clock::now() > deadline) return false;
            std::this_thread::yield();
        }
        return true;
    }

    void shutdown() {
        if (!th_.joinable()) return;
        stop_.store(true, std::memory_order_release);
        th_.join();
    }

    ~Backend() { shutdown(); }

private:
    explicit Backend(const Options& o) : opts_(o) {
        Registry::instance();  // construct first => destroyed last (backend flushes loggers at exit)
        detail::backend_started().store(true);
        running_.store(true);
        th_ = std::thread([this] { run(); });
    }

    static constexpr int kMaxPerQueuePerPass = 4096;

    void pin_thread() {
#if defined(__linux__)
        if (opts_.backend_cpu >= 0) {
            cpu_set_t set;
            CPU_ZERO(&set);
            CPU_SET(opts_.backend_cpu, &set);
            pthread_setaffinity_np(pthread_self(), sizeof set, &set);
        }
#endif
    }

    std::size_t drain_pass() {
        if (has_pending_.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> g(mu_);
            for (auto& q : pending_) local_.push_back(std::move(q));
            pending_.clear();
            has_pending_.store(false, std::memory_order_relaxed);
        }
        batch_.clear();
        batch_loggers_.clear();
        for (auto it = local_.begin(); it != local_.end();) {
            detail::ThreadQueue& tq = **it;
            const bool closed = tq.closed.load(std::memory_order_acquire);  // read BEFORE draining
            int cnt = 0;
            std::uint32_t n;
            while (cnt < kMaxPerQueuePerPass) {
                const std::byte* p = tq.q.peek(n);
                if (!p) break;
                decode_record(p);
                tq.q.pop(n);
                ++cnt;
            }
            // thread exited and ring was fully drained => retire this queue
            if (closed && cnt < kMaxPerQueuePerPass) it = local_.erase(it);
            else ++it;
        }
        if (batch_.empty()) return 0;

        // Merge records from different threads into global timestamp order.
        std::stable_sort(batch_.begin(), batch_.end(),
                         [](const Entry& a, const Entry& b) { return a.ticks < b.ticks; });
        bool urgent = false;
        for (std::size_t i = 0; i < batch_.size(); ++i) {
            Entry& e = batch_[i];
            e.wall_ns = clock_.to_wall_ns(e.ticks);
            batch_loggers_[i]->dispatch(e, scratch_);
            urgent |= e.level >= Level::Error;
        }
        if (urgent) flush_sinks();
        return batch_.size();
    }

    void decode_record(const std::byte* p) {
        detail::RecordHeader h;
        std::memcpy(&h, p, sizeof h);
        Entry e;
        e.ticks = h.ticks;
        e.wall_ns = 0;
        e.logger = h.logger->name();
        e.thread_id = h.tid;
        e.level = static_cast<Level>(h.level);
        h.decode(p + sizeof h, h.fmt, e.message);
        batch_.push_back(std::move(e));
        batch_loggers_.push_back(h.logger);
    }

    void flush_sinks() { Registry::instance().for_each([](Logger& l) { l.flush_sinks(); }); }

    void run() {
        pin_thread();
        unsigned idle = 0;
        bool dirty = false;
        for (;;) {
            const std::uint64_t req = flush_req_.load(std::memory_order_acquire);
            const bool stopping = stop_.load(std::memory_order_acquire);
            clock_.refine();

            if (drain_pass() > 0) {
                dirty = true;
                idle = 0;
                continue;
            }
            // All queues were empty in this pass.
            if (dirty || req > flush_done_.load(std::memory_order_relaxed)) {
                flush_sinks();
                dirty = false;
            }
            if (req > flush_done_.load(std::memory_order_relaxed))
                flush_done_.store(req, std::memory_order_release);
            if (stopping) break;

            if (opts_.spin || ++idle < 200) cpu_relax();
            else if (idle < 400) std::this_thread::yield();
            else std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
        running_.store(false, std::memory_order_release);
    }

    Options opts_;
    TickClock clock_;
    std::thread th_;
    std::atomic<bool> stop_{false}, running_{false};
    std::atomic<std::uint64_t> flush_req_{0}, flush_done_{0};

    std::mutex mu_;  // guards pending_ and next_tid_
    std::vector<std::shared_ptr<detail::ThreadQueue>> pending_;
    std::atomic<bool> has_pending_{false};
    std::uint32_t next_tid_{0};

    // backend-thread-only state
    std::vector<std::shared_ptr<detail::ThreadQueue>> local_;
    std::vector<Entry> batch_;
    std::vector<Logger*> batch_loggers_;
    std::string scratch_;
};

namespace detail {

struct ThreadHandle {
    std::shared_ptr<ThreadQueue> q;
    ThreadHandle() : q(Backend::instance().register_thread()) {}
    ~ThreadHandle() { q->closed.store(true, std::memory_order_release); }
};

FASTLOG_NOINLINE inline ThreadQueue* register_local() {
    thread_local ThreadHandle h;
    return h.q.get();
}

// Hot path accessor: a constant-initialised thread_local pointer => no guard variable, one TLS load.
inline ThreadQueue& local_queue() {
    static thread_local ThreadQueue* tq = nullptr;
    if (FASTLOG_UNLIKELY(tq == nullptr)) tq = register_local();
    return *tq;
}

inline void crash_handler(int sig) {
    Backend::instance().flush(std::chrono::milliseconds(250));
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

}  // namespace detail

// ====================================================================== public API

/// Configure the backend before the first logging call.
/// @return false if the backend has already started.
inline bool configure(const Options& o) {
    if (detail::backend_started().load()) return false;
    detail::options_storage() = o;
    return true;
}

inline Logger& get_logger(const std::string& name) { return Registry::instance().get(name); }
/// Get or create the default named logger.
inline Logger& default_logger() { return get_logger("default"); }
/// Set the default logger runtime level.
inline void set_level(Level level) { default_logger().set_level(level); }
/// Set the default logger output pattern.
inline void set_pattern(std::string pattern) { default_logger().set_pattern(std::move(pattern)); }
/// Configure the default logger to write to a file.
inline Logger& to_file(const std::string& path) {
    Logger& logger = default_logger();
    logger.clear_sinks();
    logger.add_sink(std::make_shared<FileSink>(path));
    return logger;
}

// Wait until all messages logged so far are written and flushed.
inline bool flush(std::chrono::milliseconds timeout = std::chrono::milliseconds::max()) {
    return Backend::instance().flush(timeout);
}
// Drain everything and stop the backend thread (also happens automatically at exit).
inline void shutdown() { Backend::instance().shutdown(); }
// Number of messages dropped because a ring buffer was full (FullPolicy::Drop).
inline std::uint64_t dropped_count() { return detail::g_dropped.load(std::memory_order_relaxed); }

// Best-effort: on SIGSEGV/SIGABRT/... try to flush pending logs (up to 250ms) before dying.
inline void install_crash_flush() {
    for (int s : {SIGSEGV, SIGABRT, SIGFPE, SIGILL}) std::signal(s, detail::crash_handler);
#ifdef SIGBUS
    std::signal(SIGBUS, detail::crash_handler);
#endif
}

}  // namespace fastlog

// ---------------------------------------------------------------------- macros
// Compile-time filtering: define FASTLOG_ACTIVE_LEVEL (0=TRACE .. 5=FATAL, 6=OFF) before including
// this header; disabled levels compile to nothing (arguments are not even evaluated).
#define FASTLOG_LEVEL_TRACE 0
#define FASTLOG_LEVEL_DEBUG 1
#define FASTLOG_LEVEL_INFO 2
#define FASTLOG_LEVEL_WARN 3
#define FASTLOG_LEVEL_ERROR 4
#define FASTLOG_LEVEL_FATAL 5
#define FASTLOG_LEVEL_OFF 6
#ifndef FASTLOG_ACTIVE_LEVEL
#  define FASTLOG_ACTIVE_LEVEL FASTLOG_LEVEL_TRACE
#endif

#define FASTLOG_IMPL_(lg, LVL, ...) (lg).log(::fastlog::Level::LVL, __VA_ARGS__)
#define FASTLOG_NOP_ ((void)0)
#ifndef FASTLOG_SHORT_MACROS
#  define FASTLOG_SHORT_MACROS 1
#endif
#if FASTLOG_SHORT_MACROS
#  ifndef LOG_TRACE
#    if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_TRACE
#      define LOG_TRACE(...) FASTLOG_IMPL_(::fastlog::default_logger(), Trace, __VA_ARGS__)
#    else
#      define LOG_TRACE(...) FASTLOG_NOP_
#    endif
#  endif
#  ifndef LOG_DEBUG
#    if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_DEBUG
#      define LOG_DEBUG(...) FASTLOG_IMPL_(::fastlog::default_logger(), Debug, __VA_ARGS__)
#    else
#      define LOG_DEBUG(...) FASTLOG_NOP_
#    endif
#  endif
#  ifndef LOG_INFO
#    if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_INFO
#      define LOG_INFO(...) FASTLOG_IMPL_(::fastlog::default_logger(), Info, __VA_ARGS__)
#    else
#      define LOG_INFO(...) FASTLOG_NOP_
#    endif
#  endif
#  ifndef LOG_WARN
#    if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_WARN
#      define LOG_WARN(...) FASTLOG_IMPL_(::fastlog::default_logger(), Warn, __VA_ARGS__)
#    else
#      define LOG_WARN(...) FASTLOG_NOP_
#    endif
#  endif
#  ifndef LOG_ERROR
#    if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_ERROR
#      define LOG_ERROR(...) FASTLOG_IMPL_(::fastlog::default_logger(), Error, __VA_ARGS__)
#    else
#      define LOG_ERROR(...) FASTLOG_NOP_
#    endif
#  endif
#  ifndef LOG_FATAL
#    if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_FATAL
#      define LOG_FATAL(...) FASTLOG_IMPL_(::fastlog::default_logger(), Fatal, __VA_ARGS__)
#    else
#      define LOG_FATAL(...) FASTLOG_NOP_
#    endif
#  endif
#endif
#if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_TRACE
#  define FASTLOG_TRACE(lg, ...) FASTLOG_IMPL_(lg, Trace, __VA_ARGS__)
#else
#  define FASTLOG_TRACE(lg, ...) FASTLOG_NOP_
#endif
#if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_DEBUG
#  define FASTLOG_DEBUG(lg, ...) FASTLOG_IMPL_(lg, Debug, __VA_ARGS__)
#else
#  define FASTLOG_DEBUG(lg, ...) FASTLOG_NOP_
#endif
#if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_INFO
#  define FASTLOG_INFO(lg, ...) FASTLOG_IMPL_(lg, Info, __VA_ARGS__)
#else
#  define FASTLOG_INFO(lg, ...) FASTLOG_NOP_
#endif
#if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_WARN
#  define FASTLOG_WARN(lg, ...) FASTLOG_IMPL_(lg, Warn, __VA_ARGS__)
#else
#  define FASTLOG_WARN(lg, ...) FASTLOG_NOP_
#endif
#if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_ERROR
#  define FASTLOG_ERROR(lg, ...) FASTLOG_IMPL_(lg, Error, __VA_ARGS__)
#else
#  define FASTLOG_ERROR(lg, ...) FASTLOG_NOP_
#endif
#if FASTLOG_ACTIVE_LEVEL <= FASTLOG_LEVEL_FATAL
#  define FASTLOG_FATAL(lg, ...) FASTLOG_IMPL_(lg, Fatal, __VA_ARGS__)
#else
#  define FASTLOG_FATAL(lg, ...) FASTLOG_NOP_
#endif
