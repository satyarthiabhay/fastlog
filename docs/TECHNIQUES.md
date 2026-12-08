# Low-Latency Technique Catalogue

| Technique | Location | Purpose | Cost/trade-off | Alternative |
|---|---|---|---|---|
| Per-thread SPSC byte queue | `ring_buffer.hpp`, `SpscByteQueue` | Avoid cross-producer contention | Ring may fill and need block/drop; ordering only per thread | Mutex queue, MPSC/MPMC ring |
| Acquire/release publication | `ring_buffer.hpp`, `commit/peek` | Publish payload and index in C++ memory model | One atomic release/acquire pair and cache traffic | Seq-cst (simpler but costlier) |
| Cached ring indices | `tail_cache_`, `head_cache_` | Avoid touching shared cache line on every reserve/pop | Adds stale-index checks and refresh logic | Always load shared index |
| Cache-line alignment | `ring_buffer.hpp`, `kCacheLine` | Separate producer/consumer atomic state | 64-byte padding and alignment | Unaligned atomics; false sharing |
| Constant-initialised TLS pointer | `logger.hpp`, `detail::local_queue` | Avoid TLS guard on the normal path | First call pays registration | Eager thread registration |
| Deferred formatting | `logger.hpp`, `Backend::decode_record` | Keep caller free of formatting/I/O | Backend memory and decode CPU | Immediate formatting |
| Type-erased decode | `RecordHeader::decode`, `detail::decode` | Backend knows argument types without virtual call | Function-pointer dispatch and instantiated template code | Tag dispatch/variant |
| Variadic encoding | `detail::enqueue`, `write_arg` | Encode supported argument types | Template instantiation and copy cost | Runtime type-tagged encoder |
| Concepts | `detail::Encodable`, `Arith`, `StrLike` | Compile-time API constraints | Added instantiation diagnostics | Runtime type checks |
| Compile-time level stripping | `FASTLOG_ACTIVE_LEVEL`, macro guards | Remove disabled calls | Macro complexity | Runtime-only filter |
| RAII | `Backend`, `ThreadHandle`, sink classes | Resource lifetime and thread retirement | Constructor/destructor lock/signal edge cases | Manual lifecycle |
| RDTSC timestamps | `clock.hpp`, `now_ticks` | Cheap caller timestamp | Calibration assumptions and portability | steady clock |
| Backend wall-clock calibration | `TickClock` | Convert ticks without a syscall in caller | Floating estimate drifts | wall-clock read per record |
| Per-thread FIFO/global timestamp batch | `Backend::drain_pass` | Preserve FIFO and best-effort global order | Sort every batch | enqueue sequence only |
| Drop versus block | `FullPolicy`, `try_reserve` loop | Choose availability or losslessness | Drop loses data; block adds latency | Always block |
| Pointer format strings | `RecordHeader::fmt` | Avoid copying format source | Format string lifetime must remain valid | Copy format bytes |
| Page prefaulting | optional design in `Options` | Reduce first-use faults | OS/memory policy complexity | lazy allocation |
| CPU affinity | `Backend::pin_thread`, benchmark pin function | Reduce migration | Platform-specific, requires privileges/isolation | scheduler policy |
| Adaptive backend backoff | `Backend::run` | Preserve throughput while avoiding constant CPU | Spin mode wastes a core | fixed sleep/yield |
| Batched sink dispatch | `Backend::drain_pass`, scratch buffer | Fewer dispatches/format allocations | Sorting and scratch memory | record-by-record I/O |
| Header-only packaging | public include, CMake interface target | Fast integration and no binary ABI | Template instantiation cost | shared/static library |
| Sanitizer testing | CMake `FASTLOG_SANITIZE`, CI | Find concurrency/memory defects | Slower; TSan constraints | stress only |
| Benchmark methodology | `benchmarks/bench_latency.cpp` | Report caller percentiles under pacing | Environment noise and coordinated omission | throughput-only benchmark |

Pacing avoids measuring only queue-full flood behavior. Percentile data is sorted from all producer
samples and reported for p50/p90/p99/p99.9/max. Pinnings, CPU governors and isolated cores must be
stated rather than implied.
