#include <fastlog/fastlog.hpp>

int main() {
    auto& logger = fastlog::get_logger("sinks");
    logger.clear_sinks();

    // One backend-formatted line is sent to every attached sink.
    logger.add_sink(std::make_shared<fastlog::ConsoleSink>());
    logger.add_sink(std::make_shared<fastlog::FileSink>("sinks.log", true));
    logger.add_sink(std::make_shared<fastlog::RotatingFileSink>("sinks.rot.log", 4096, 3));
    FASTLOG_INFO(logger, "this line goes to all three sinks");
    fastlog::flush();
    return 0;
}
