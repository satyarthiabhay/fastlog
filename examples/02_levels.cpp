#define FASTLOG_ACTIVE_LEVEL FASTLOG_LEVEL_INFO
#include <fastlog/fastlog.hpp>

#include <memory>
#include <string>

int main() {
    auto& logger = fastlog::default_logger();
    logger.clear_sinks();
    auto sink = std::make_shared<fastlog::MemorySink>();
    logger.add_sink(sink);
    fastlog::set_level(fastlog::Level::Warn);

    LOG_TRACE("removed at compile time");
    LOG_INFO("removed by the runtime level");
    LOG_WARN("passes both checks");
    if (!fastlog::flush()) return 1;

    const auto lines = sink->lines();
    return lines.size() == 1 && lines.front().find("passes both checks") != std::string::npos
        ? 0
        : 1;
}
