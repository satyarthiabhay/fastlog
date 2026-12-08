#include <fastlog/fastlog.hpp>
#include <thread>
#include <vector>

int main() {
    fastlog::Options options;
    options.full_policy = fastlog::FullPolicy::Block;
    if (!fastlog::configure(options)) return 1;

    auto& logger = fastlog::get_logger("multi");
    logger.set_pattern("%v");
    std::vector<std::thread> threads;

    // Each producer writes to its own SPSC queue.
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 100; ++i) FASTLOG_INFO(logger, "t={} i={}", t, i);
        });
    }

    for (auto& thread : threads) thread.join();
    fastlog::flush();
    return 0;
}
