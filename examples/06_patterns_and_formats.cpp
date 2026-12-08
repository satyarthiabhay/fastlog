#include <fastlog/fastlog.hpp>

int main() {
    auto& logger = fastlog::get_logger("formats");
    logger.set_pattern("[%l] %n %v");

    // Formatting happens on the backend, not in this call.
    FASTLOG_INFO(logger, "float={:.2f} hex={:x} right={:>10} zero={:08d}",
                 12.345, 255, "x", 42);
    fastlog::flush();
    return 0;
}
