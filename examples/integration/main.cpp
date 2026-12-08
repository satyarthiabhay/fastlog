#include <fastlog/fastlog.hpp>

int main() {
    FASTLOG_INFO(fastlog::get_logger("integration"), "hello from an installed fastlog package");
    fastlog::flush();
    return 0;
}
