# fastlog Examples

| Use case | File | What it demonstrates |
|---|---|---|
| Hello/default | `01_hello_default.cpp` | Zero-config logger and default short macros |
| Levels | `02_levels.cpp` | Runtime level filtering and compile-time stripping |
| Named loggers | `03_named_loggers.cpp` | Independent named loggers |
| Sinks | `04_sinks.cpp` | Console, file and rotating sinks |
| Custom sink | `05_custom_sink.cpp` | User-defined Sink implementation |
| Patterns/formats | `06_patterns_and_formats.cpp` | Pattern specifiers and backend format specs |
| Multithreaded | `07_multithreaded.cpp` | Concurrent producers with per-thread FIFO order |
| Short-lived threads | `08_short_lived_threads.cpp` | Queue draining after thread exit |
| Backpressure | `09_backpressure.cpp` | Drop policy and dropped counter |
| Low latency | `10_low_latency_config.cpp` | Queue, spin and optional pinning configuration |
| Lifecycle | `11_flush_shutdown_crash.cpp` | Flush, shutdown and crash hook |
| Trading simulation | `12_trading_engine_sim.cpp` | Staged market-data, strategy and gateway calls |
| Integration | `examples/integration/main.cpp` | Linking through the installed package or FetchContent |

Build and run all in-tree examples with the normal project commands:

```powershell
cmake -S . -B build -DFASTLOG_BUILD_TESTS=ON -DFASTLOG_BUILD_EXAMPLES=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The logger's multithreading scenarios are covered both by CTest examples and focused tests in
`tests/test_main.cpp`: SPSC queue stress/wrap, concurrent producers with per-producer FIFO
verification, and short-lived producer threads with a no-lost-record count. The tests use the
Block policy so queue pressure cannot silently discard expected test messages; the backpressure
example separately demonstrates Drop and reports the observed counter.

Try the integration project with the installed package using `find_package` (install fastlog
first), or use `-DFASTLOG_USE_FETCHCONTENT=ON` to consume the local source tree directly.
