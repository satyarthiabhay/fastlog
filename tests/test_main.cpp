// Dependency-free tests (no gtest needed). Build with -fsanitize=thread to check the lock-free code.
#include <fastlog/fastlog.hpp>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <set>
#include <sstream>
#include <thread>

static int g_failed = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "CHECK FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failed;                                                              \
        }                                                                            \
    } while (0)

using namespace fastlog;

// ---------------------------------------------------------------- ring buffer
static void test_ring_basic() {
    SpscByteQueue q(256);
    std::uint32_t n;
    CHECK(q.peek(n) == nullptr);
    auto* p = q.try_reserve(16);
    CHECK(p != nullptr);
    std::memcpy(p, "0123456789abcdef", 16);
    q.commit();
    const std::byte* r = q.peek(n);
    CHECK(r != nullptr && n == 16 && std::memcmp(r, "0123456789abcdef", 16) == 0);
    q.pop(n);
    CHECK(q.peek(n) == nullptr);
    CHECK(q.try_reserve(1000) == nullptr);  // larger than the ring
}

static void test_ring_full_and_wrap() {
    SpscByteQueue q(128);
    int pushed = 0;
    while (auto* p = q.try_reserve(24)) {  // 32 bytes per record -> 4 fit
        std::memset(p, pushed, 24);
        q.commit();
        ++pushed;
    }
    CHECK(pushed == 4);
    std::uint32_t n = 0;
    for (int round = 0; round < 1000; ++round) {  // force many wraps with odd sizes
        const std::byte* r = q.peek(n);
        CHECK(r != nullptr);
        q.pop(n);
        auto* p = q.try_reserve(8 + (round % 5) * 8);
        CHECK(p != nullptr);
        q.commit();
        while (q.peek(n)) q.pop(n);  // drain so the next reserve always has room
        p = q.try_reserve(24);
        CHECK(p != nullptr);
        q.commit();
        p = q.try_reserve(24);
        CHECK(p != nullptr);
        q.commit();
    }
}

static void test_ring_spsc_stress() {
    SpscByteQueue q(1 << 12);  // small => constant wrapping + full conditions
    constexpr std::uint64_t kCount = 300000;
    std::thread prod([&] {
        std::mt19937 rng(1);
        for (std::uint64_t i = 0; i < kCount; ++i) {
            const std::size_t extra = rng() % 100;
            std::byte* p;
            while ((p = q.try_reserve(8 + extra)) == nullptr) cpu_relax();
            std::memcpy(p, &i, 8);
            std::memset(p + 8, static_cast<int>(i & 0xFF), extra);
            q.commit();
        }
    });
    std::mt19937 rng(1);
    for (std::uint64_t i = 0; i < kCount; ++i) {
        const std::size_t extra = rng() % 100;
        std::uint32_t n;
        const std::byte* p;
        while ((p = q.peek(n)) == nullptr) cpu_relax();
        std::uint64_t seq;
        std::memcpy(&seq, p, 8);
        bool ok = (seq == i) && (n == 8 + extra);
        for (std::size_t k = 0; k < extra && ok; ++k) ok = (p[8 + k] == std::byte(i & 0xFF));
        if (!ok) { CHECK(ok); break; }
        q.pop(n);
    }
    prod.join();
}

// ---------------------------------------------------------------- logger
static std::shared_ptr<MemorySink> make_logger(const char* name, Level lvl, const char* pattern = "%l|%v") {
    auto& lg = get_logger(name);
    lg.clear_sinks();
    auto mem = std::make_shared<MemorySink>();
    lg.add_sink(mem);
    lg.set_pattern(pattern);
    lg.set_level(lvl);
    return mem;
}

static void test_formatting() {
    auto mem = make_logger("fmt", Level::Trace);
    auto& lg = get_logger("fmt");
    const std::string s = "std::string";
    const std::string_view sv = "view";
    FASTLOG_INFO(lg, "int={} neg={} u64={} dbl={} flt={}", 42, -7, 18446744073709551615ULL, 3.5, 0.25f);
    FASTLOG_WARN(lg, "str={} lit={} sv={} bool={} {} char={}", s, "lit", sv, true, false, 'x');
    FASTLOG_ERROR(lg, "escaped {{}} and {} end", 1);
    FASTLOG_DEBUG(lg, "no args");
    FASTLOG_TRACE(lg, "missing arg {} {}", 5);
    FASTLOG_INFO(lg, "formats {:.2f} {:x} {:>10} {:08d}", 3.14159, 255, "x", 42);
    flush();
    auto lines = mem->lines();
    CHECK(lines.size() == 6);
    if (lines.size() == 6) {
        CHECK(lines[0] == "INFO|int=42 neg=-7 u64=18446744073709551615 dbl=3.5 flt=0.25");
        CHECK(lines[1] == "WARN|str=std::string lit=lit sv=view bool=true false char=x");
        CHECK(lines[2] == "ERROR|escaped {} and 1 end");
        CHECK(lines[3] == "DEBUG|no args");
        CHECK(lines[4] == "TRACE|missing arg 5 ");
        CHECK(lines[5] == "INFO|formats 3.14 ff          x 00000042");
    }
}

static void test_level_filter() {
    auto mem = make_logger("lvl", Level::Warn);
    auto& lg = get_logger("lvl");
    lg.info("dropped by runtime level");
    lg.warn("kept {}", 1);
    lg.error("kept {}", 2);
    flush();
    CHECK(mem->lines().size() == 2);
    lg.set_level(Level::Off);
    lg.fatal("nothing");
    flush();
    CHECK(mem->lines().size() == 2);
}

static void test_pattern_and_time() {
    auto mem = make_logger("pat", Level::Info, "%D [%n] t=%t %v %%");
    get_logger("pat").info("hello");
    flush();
    auto lines = mem->lines();
    CHECK(lines.size() == 1);
    if (lines.size() == 1) {
        // "YYYY-MM-DD HH:MM:SS.nnnnnnnnn [pat] t=N hello %"
        const std::string& l = lines[0];
        CHECK(l.size() > 30 && l[4] == '-' && l[10] == ' ' && l[19] == '.');
        CHECK(l.find("[pat]") != std::string::npos);
        CHECK(l.find(" hello %") != std::string::npos);
        // timestamp must be close to "now"
        std::tm tm{};
        std::istringstream ss(l.substr(0, 19));
        ss >> std::get_time(&tm, "%Y-%m-%d %H:%M:%S");
        std::time_t logged;
#ifdef _WIN32
        logged = _mkgmtime(&tm);
#else
        logged = timegm(&tm);
#endif
        CHECK(std::llabs(static_cast<long long>(std::time(nullptr) - logged)) <= 2);
    }
}

static void test_multithread_all_arrive_in_order() {
    auto mem = make_logger("mt", Level::Info, "%v");
    auto& lg = get_logger("mt");
    constexpr int kThreads = 8, kPer = 20000;
    std::vector<std::thread> ts;
    for (int t = 0; t < kThreads; ++t)
        ts.emplace_back([&, t] {
            for (int i = 0; i < kPer; ++i) lg.info("t={} i={}", t, i);
        });
    for (auto& t : ts) t.join();
    flush();
    auto lines = mem->lines();
    CHECK(lines.size() == std::size_t(kThreads) * kPer);
    std::vector<int> next(kThreads, 0);
    bool ordered = true;
    for (auto& l : lines) {
        int t = 0, i = 0;
        std::sscanf(l.c_str(), "t=%d i=%d", &t, &i);
        if (i != next[t]++) { ordered = false; break; }
    }
    CHECK(ordered);  // per-thread FIFO order must be preserved
}

static void test_thread_exit_drained() {
    auto mem = make_logger("exit", Level::Info, "%v");
    auto& lg = get_logger("exit");
    for (int round = 0; round < 50; ++round)
        std::thread([&] { for (int i = 0; i < 100; ++i) lg.info("x"); }).join();  // thread dies right away
    flush();
    CHECK(mem->lines().size() == 5000);
}

static void test_multiple_loggers_independent() {
    auto a = make_logger("A", Level::Info, "A:%v");
    auto b = make_logger("B", Level::Info, "B:%v");
    get_logger("A").info("1");
    get_logger("B").info("2");
    flush();
    CHECK(a->lines().size() == 1 && a->lines()[0] == "A:1");
    CHECK(b->lines().size() == 1 && b->lines()[0] == "B:2");
}

static void test_file_and_rotation() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "fastlog_test_rot";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string path = (dir / "app.log").string();
    {
        auto& lg = get_logger("rot");
        lg.clear_sinks();
        lg.set_pattern("%v");
        lg.set_level(Level::Info);
        lg.add_sink(std::make_shared<RotatingFileSink>(path, 2000, 3));
        for (int i = 0; i < 500; ++i) lg.info("line number {} xxxxxxxxxxxxxxxxxxxx", i);
        flush();
        lg.clear_sinks();
    }
    CHECK(fs::exists(path));
    CHECK(fs::exists(path + ".1"));
    CHECK(fs::exists(path + ".3"));
    CHECK(!fs::exists(path + ".4"));
    CHECK(fs::file_size(path) <= 2000);
    fs::remove_all(dir);
}

static void test_drop_policy_counts() {
    // Uses the shared backend; just verify the counter API is sane (policy tested in bench).
    CHECK(dropped_count() == 0);
}

int main() {
    Options o;
    o.full_policy = FullPolicy::Block;  // tests must not lose messages
    CHECK(configure(o));

    test_ring_basic();
    test_ring_full_and_wrap();
    test_ring_spsc_stress();
    test_formatting();
    test_level_filter();
    test_pattern_and_time();
    test_multithread_all_arrive_in_order();
    test_thread_exit_drained();
    test_multiple_loggers_independent();
    test_file_and_rotation();
    test_drop_policy_counts();
    CHECK(!configure(o));  // backend already running

    if (g_failed == 0) std::puts("ALL TESTS PASSED");
    else std::printf("%d CHECK(S) FAILED\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
