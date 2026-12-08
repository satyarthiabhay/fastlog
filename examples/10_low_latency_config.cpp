#include <fastlog/fastlog.hpp>

int main() {
    fastlog::Options options;
    options.full_policy = fastlog::FullPolicy::Drop;
    options.spin = true;
    if (!fastlog::configure(options)) return 1;

    auto& logger = fastlog::get_logger("latency");
    logger.clear_sinks();
    logger.add_sink(std::make_shared<fastlog::NullSink>());
    FASTLOG_INFO(logger, "configured for low latency");
    fastlog::flush();
    return 0;
}
