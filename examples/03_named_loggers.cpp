#include <fastlog/fastlog.hpp>

int main() {
    auto& market = fastlog::get_logger("market");
    auto& risk = fastlog::get_logger("risk");
    market.set_level(fastlog::Level::Info);
    risk.set_level(fastlog::Level::Warn);
    FASTLOG_INFO(market, "feed {} connected", "ITCH");
    FASTLOG_WARN(risk, "notional {} exceeds {}", 125000, 100000);
    fastlog::flush();
    return 0;
}
