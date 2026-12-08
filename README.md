# fastlog

> **Log now. Format later.**

fastlog is my dependency-free, header-only C++20 logging portfolio project. It explores a
per-thread SPSC byte ring and backend-deferred formatting, with measurements and limitations
documented rather than promises of universal speed. AI assistance was used during development;
the implementation, design choices and validation are presented for technical review.

```cpp
#include <fastlog/fastlog.hpp>

int main() {
    LOG_INFO("order id={} px={} qty={} side={}", 1001, 101.25, 300, "BUY");
    fastlog::flush();
}
```

Short macros are enabled by default and collision-guarded; define
`FASTLOG_SHORT_MACROS=0` before including the header to disable them. The `FASTLOG_*`
named-logger API is also available.

## Start here

| I want to... | Go to |
|---|---|
| Learn and run examples | [examples/README.md](examples/README.md) |
| Understand the architecture | [docs/HLD.md](docs/HLD.md) |
| Inspect ring and atomic details | [docs/LLD.md](docs/LLD.md) |
| See diagrams | [docs/UML.md](docs/UML.md) |
| Study techniques and trade-offs | [docs/TECHNIQUES.md](docs/TECHNIQUES.md) |
| Compare other logging designs | [docs/COMPARISON.md](docs/COMPARISON.md) |
| Review optimization evidence | [docs/OPTIMIZATION_LOG.md](docs/OPTIMIZATION_LOG.md) |
| Check standards compliance | [docs/STANDARDS.md](docs/STANDARDS.md) |
| Reproduce benchmark numbers | [docs/baseline.txt](docs/baseline.txt) |

## Features

- Runtime levels: trace, debug, info, warn, error, fatal and off.
- Compile-time filtering with `FASTLOG_ACTIVE_LEVEL`.
- Named loggers with independent levels, patterns and sinks.
- `ConsoleSink`, `FileSink`, `RotatingFileSink`, `MemorySink`, `NullSink` and custom `Sink`.
- Backend format specs: `{}`, `{:.2f}`, `{:x}`, `{:>10}` and `{:08d}`.
- Pattern fields: `%D`, `%l`, `%n`, `%t`, `%v` and `%%`.
- Drop or block ring-full policy.
- Linux backend CPU pinning and optional backend busy-spin mode.
- Flush, shutdown, drop count and best-effort crash flush APIs.

## Build and test

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

What is tested:

| Coverage | Implementation |
|---|---|
| Ring reserve, wrap, full and SPSC stress | `tests/test_main.cpp` |
| Multithread FIFO: 8 threads x 20,000 logs | `tests/test_main.cpp` |
| Short-lived threads and no lost logs | `tests/test_main.cpp` |
| Formatting, levels, patterns, file rotation, named loggers | `tests/test_main.cpp` |
| Every documented use case | CTest targets `example_*` in `examples/` |
| Caller-thread latency and concurrency | `benchmarks/bench_latency.cpp` |
| Memory/UB/concurrency | CMake `FASTLOG_SANITIZE=address|undefined|thread` |

Example:

```powershell
cmake -S . -B build-tsan -DFASTLOG_SANITIZE=thread `
  -DFASTLOG_BUILD_BENCH=OFF -DFASTLOG_BUILD_EXAMPLES=OFF
cmake --build build-tsan --parallel
ctest --test-dir build-tsan --output-on-failure
```

The Windows host in `docs/baseline.txt` could not run passing sanitizer binaries because the
available MinGW runtime lacked ASan/UBSan/TSan runtimes. CI is configured to run them on supported Linux runners.

## Benchmark

```powershell
build\bench_latency.exe --threads 1,2,4 --msgs 200000 --gap-ns 1000
```

The benchmark measures caller-thread p50/p90/p99/p99.9/max and uses a null sink.
It also includes a simple mutex+`snprintf` synchronous baseline. If spdlog is installed,
CMake enables an optional async row. There are no Quill/fmtlog/NanoLog benchmark adapters.
See [docs/COMPARISON.md](docs/COMPARISON.md) for what the current benchmark can and cannot tell us.

Machine-specific measured results are in [docs/baseline.txt](docs/baseline.txt).
No number in the README is claimed as portable performance.

## Consume in another project

```cmake
include(FetchContent)
FetchContent_Declare(
    fastlog
    GIT_REPOSITORY https://github.com/<you>/fastlog.git
    GIT_TAG v1.0.0)
FetchContent_MakeAvailable(fastlog)

target_link_libraries(my_app PRIVATE fastlog::fastlog)
```

After `cmake --install build --prefix <prefix>`, use:

```cmake
find_package(fastlog REQUIRED)
target_link_libraries(my_app PRIVATE fastlog::fastlog)
```

The small integration project also has a FetchContent mode:

```powershell
cmake -S examples/integration -B build-integration `
  -DFASTLOG_USE_FETCHCONTENT=ON
cmake --build build-integration
```

## Known limitations

- Format specs are intentionally limited.
- Arguments must be arithmetic or supported string-like types.
- Strings are copied into the ring.
- Crash flushing is best-effort and not async-signal-safe under the C++ standard.
- Windows/macOS CPU pinning is currently limited or a no-op.

## License

MIT
