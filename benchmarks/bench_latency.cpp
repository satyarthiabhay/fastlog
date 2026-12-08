// Per-call latency benchmark: how long does the *calling thread* spend inside the log statement?
//
//   ./bench_latency [--threads 1,2,4] [--msgs 200000] [--gap-ns 1000]
//                   [--backend-cpu N] [--first-cpu N] [--spin]
//
// --gap-ns     busy-wait between log calls (models a trading thread doing real work in between;
//              0 = flood the logger as fast as possible, which just measures queue-full behaviour)
// --first-cpu  pin producer i to core (first-cpu + i)
// For meaningful numbers: Release build, performance governor, isolated cores, no other load.
#include <fastlog/fastlog.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef FASTLOG_BENCH_SPDLOG
#  include <spdlog/async.h>
#  include <spdlog/sinks/null_sink.h>
#  include <spdlog/spdlog.h>
#endif

using Clock = std::chrono::steady_clock;

static double g_ns_per_tick = 1.0;
static void calibrate() {
    const auto t0 = Clock::now();
    const auto c0 = fastlog::now_ticks();
    while (Clock::now() - t0 < std::chrono::milliseconds(100)) {}
    const auto c1 = fastlog::now_ticks();
    const auto t1 = Clock::now();
    g_ns_per_tick = double(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / double(c1 - c0);
}

static void pin(int cpu) {
#if defined(__linux__)
    if (cpu < 0) return;
    cpu_set_t s;
    CPU_ZERO(&s);
    CPU_SET(cpu, &s);
    pthread_setaffinity_np(pthread_self(), sizeof s, &s);
#else
    (void)cpu;
#endif
}

struct Config {
    std::vector<int> threads{1, 2, 4};
    std::size_t msgs = 200000;
    std::uint64_t gap_ns = 1000;
    int first_cpu = -1;
    int backend_cpu = -1;
    bool spin = false;
} cfg;

// ---- naive baseline: global mutex + snprintf + fwrite to /dev/null (what a quick custom logger does)
struct MutexLogger {
    std::mutex m;
    std::FILE* f = std::fopen("/dev/null", "w");
    void info(int id, double px, int qty, const char* side) {
        std::lock_guard<std::mutex> g(m);
        char buf[256];
        const auto now = std::chrono::system_clock::now().time_since_epoch().count();
        const int n = std::snprintf(buf, sizeof buf, "%lld [INFO] order id=%d px=%g qty=%d side=%s\n",
                                    static_cast<long long>(now), id, px, qty, side);
        std::fwrite(buf, 1, static_cast<std::size_t>(n), f);
    }
};

struct Result {
    std::vector<double> ns;
    std::uint64_t dropped = 0;
};

template <class LogFn, class Flush>
static Result run(int threads, LogFn&& logfn, Flush&& flush) {
    std::vector<std::vector<std::uint32_t>> lat(threads);
    for (auto& v : lat) v.resize(cfg.msgs);
    const auto dropped0 = fastlog::dropped_count();
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> ts;
    for (int t = 0; t < threads; ++t)
        ts.emplace_back([&, t] {
            pin(cfg.first_cpu >= 0 ? cfg.first_cpu + t : -1);
            // warm up: touch code paths, register the thread queue, fault in memory
            for (int i = 0; i < 2000; ++i) logfn(i);
            ready.fetch_add(1);
            while (!go.load(std::memory_order_acquire)) {}
            for (std::size_t i = 0; i < cfg.msgs; ++i) {
                const auto a = fastlog::now_ticks();
                logfn(static_cast<int>(i));
                const auto b = fastlog::now_ticks();
                lat[t][i] = static_cast<std::uint32_t>(b - a);
                if (cfg.gap_ns) {
                    const auto until = Clock::now() + std::chrono::nanoseconds(cfg.gap_ns);
                    while (Clock::now() < until) {}
                }
            }
        });
    while (ready.load() < threads) std::this_thread::yield();
    go.store(true, std::memory_order_release);
    for (auto& t : ts) t.join();
    flush();
    Result r;
    for (auto& v : lat)
        for (auto x : v) r.ns.push_back(double(x) * g_ns_per_tick);
    std::sort(r.ns.begin(), r.ns.end());
    r.dropped = fastlog::dropped_count() - dropped0;
    return r;
}

static void print_row(const char* name, int threads, const Result& r) {
    auto pct = [&](double p) { return r.ns[std::min(r.ns.size() - 1, std::size_t(p / 100.0 * r.ns.size()))]; };
    std::printf("| %-26s | %7d | %7.0f | %7.0f | %8.0f | %9.0f | %10.0f | %8llu |\n", name, threads, pct(50),
                pct(90), pct(99), pct(99.9), r.ns.back(), static_cast<unsigned long long>(r.dropped));
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&] { return std::string(i + 1 < argc ? argv[++i] : ""); };
        if (a == "--threads") {
            cfg.threads.clear();
            std::string s = next();
            for (std::size_t p = 0; p < s.size();) {
                cfg.threads.push_back(std::atoi(s.c_str() + p));
                p = s.find(',', p);
                if (p == std::string::npos) break;
                ++p;
            }
        } else if (a == "--msgs") cfg.msgs = std::stoull(next());
        else if (a == "--gap-ns") cfg.gap_ns = std::stoull(next());
        else if (a == "--backend-cpu") cfg.backend_cpu = std::stoi(next());
        else if (a == "--first-cpu") cfg.first_cpu = std::stoi(next());
        else if (a == "--spin") cfg.spin = true;
    }

    calibrate();
    fastlog::Options o;
    o.queue_bytes = 8u << 20;
    o.full_policy = fastlog::FullPolicy::Drop;
    o.backend_cpu = cfg.backend_cpu;
    o.spin = cfg.spin;
    fastlog::configure(o);

    auto& lg = fastlog::get_logger("bench");
    lg.clear_sinks();
    lg.add_sink(std::make_shared<fastlog::NullSink>());
    lg.set_level(fastlog::Level::Info);

    std::printf("msgs/thread=%zu gap=%lluns tick=%.3fns hw_threads=%u\n\n", cfg.msgs,
                static_cast<unsigned long long>(cfg.gap_ns), g_ns_per_tick, std::thread::hardware_concurrency());
    std::printf("| %-26s | %7s | %7s | %7s | %8s | %9s | %10s | %8s |\n", "logger (latency in ns)", "threads", "p50",
                "p90", "p99", "p99.9", "max", "dropped");
    std::printf("|%s|%s|%s|%s|%s|%s|%s|%s|\n", std::string(28, '-').c_str(), std::string(9, '-').c_str(),
                std::string(9, '-').c_str(), std::string(9, '-').c_str(), std::string(10, '-').c_str(),
                std::string(11, '-').c_str(), std::string(12, '-').c_str(), std::string(10, '-').c_str());

    for (int th : cfg.threads) {
        {
            auto r = run(th, [&](int i) { FASTLOG_INFO(lg, "order id={} px={} qty={} side={}", i, 101.25, 300, "BUY"); },
                         [] { fastlog::flush(); });
            print_row("fastlog (async, lock-free)", th, r);
        }
        {
            MutexLogger ml;
            auto r = run(th, [&](int i) { ml.info(i, 101.25, 300, "BUY"); }, [] {});
            print_row("mutex + snprintf (sync)", th, r);
        }
#ifdef FASTLOG_BENCH_SPDLOG
        {
            static int n = 0;
            spdlog::init_thread_pool(1 << 16, 1);
            auto sp = spdlog::create_async_nb<spdlog::sinks::null_sink_mt>("sp" + std::to_string(n++));
            auto r = run(th, [&](int i) { sp->info("order id={} px={} qty={} side={}", i, 101.25, 300, "BUY"); },
                         [&] { sp->flush(); });
            print_row("spdlog async (nb)", th, r);
            spdlog::shutdown();
        }
#endif
    }
    std::printf("\nNote: numbers are from THIS machine/run. Quote your own results, with CPU model + settings.\n");
}
