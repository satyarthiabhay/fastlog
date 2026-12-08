#include <fastlog/fastlog.hpp>

int main() {
    LOG_INFO("hello {} {}", "fastlog", 1);
    return fastlog::flush(std::chrono::milliseconds(1000)) ? 0 : 1;
}
