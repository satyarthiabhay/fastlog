#include <fastlog/fastlog.hpp>
#include <atomic>
#include <thread>

int main() {
    auto& market = fastlog::get_logger("md");
    auto& strategy = fastlog::get_logger("strategy");
    auto& gateway = fastlog::get_logger("gateway");
    std::atomic<int> stage{0};

    std::thread md([&] {
        FASTLOG_INFO(market, "feed snapshot symbol={} bid={} ask={}", "FAST", 100.01, 100.02);
        stage.store(1, std::memory_order_release);
    });

    std::thread strat([&] {
        while (stage.load(std::memory_order_acquire) < 1) fastlog::cpu_relax();
        FASTLOG_INFO(strategy, "signal symbol={} side={} qty={}", "FAST", "BUY", 100);
        stage.store(2, std::memory_order_release);
    });

    std::thread gw([&] {
        while (stage.load(std::memory_order_acquire) < 2) fastlog::cpu_relax();
        FASTLOG_INFO(gateway, "order sent symbol={} qty={} px={}", "FAST", 100, 100.02);
    });

    md.join();
    strat.join();
    gw.join();
    fastlog::flush();
    return 0;
}
