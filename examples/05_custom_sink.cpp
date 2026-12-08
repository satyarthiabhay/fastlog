#include <fastlog/fastlog.hpp>
#include <cstddef>

class CounterSink final : public fastlog::Sink {
public:
    void write(std::string_view) override { ++lines; }
    std::size_t lines = 0;
};

int main() {
    auto& logger = fastlog::get_logger("counter");
    auto sink = std::make_shared<CounterSink>();
    logger.clear_sinks();
    logger.add_sink(sink);

    for (int i = 0; i < 3; ++i) FASTLOG_INFO(logger, "message {}", i);
    fastlog::flush();
    return sink->lines == 3 ? 0 : 1;
}
