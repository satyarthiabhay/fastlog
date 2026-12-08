#include <fastlog/fastlog.hpp>

int main() {
    // Best-effort only; it is not async-signal-safe.
    fastlog::install_crash_flush();
    FASTLOG_INFO(fastlog::get_logger("lifecycle"), "before explicit flush");
    if (!fastlog::flush(std::chrono::milliseconds(1000))) return 1;
    fastlog::shutdown();
    return 0;
}
