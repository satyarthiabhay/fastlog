#include <fastlog/fastlog.hpp>
#include <cstdio>

int main() {
    fastlog::Options options;
    options.queue_bytes = 256;
    options.full_policy = fastlog::FullPolicy::Drop;
    if (!fastlog::configure(options)) return 1;

    auto& logger = fastlog::get_logger("drop");
    logger.clear_sinks();
    logger.add_sink(std::make_shared<fastlog::NullSink>());

    for (int i = 0; i < 50000; ++i) FASTLOG_INFO(logger, "event {}", i);
    fastlog::flush();
    std::printf("Dropped messages: %llu\n",
                static_cast<unsigned long long>(fastlog::dropped_count()));
    return 0;
}
