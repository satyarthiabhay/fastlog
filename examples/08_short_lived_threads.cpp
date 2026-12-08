#include <fastlog/fastlog.hpp>
#include <thread>

int main() {
    fastlog::Options options;
    options.full_policy = fastlog::FullPolicy::Block;
    if (!fastlog::configure(options)) return 1;

    auto& logger = fastlog::get_logger("short");

    // Each thread logs once and exits immediately.
    for (int i = 0; i < 20; ++i) {
        std::thread([&logger, i] {
            FASTLOG_INFO(logger, "short-lived thread {}", i);
        }).join();
    }
    fastlog::flush();
    return 0;
}
