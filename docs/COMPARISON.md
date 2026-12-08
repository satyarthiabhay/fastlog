# How fastlog Compares with Other C++ Loggers

This is a design comparison, not a claim that fastlog is faster. A meaningful performance
ranking needs the same machine, compiler, messages, sinks, queue limits, overflow behavior,
thread placement, warm-up, and measurement method. The local measurements below compare
fastlog only with a deliberately simple synchronous baseline.

## First, separate the concepts

These terms describe different properties:

- **Synchronous**: the caller waits for the logging operation to finish its work. That may include
  formatting and sink output.
- **Asynchronous**: the caller submits work to a queue and returns before a backend writes it.
- **Deferred formatting**: the caller stores raw arguments; a backend formats them later.
- **Queue topology**: who produces to which queue, who consumes it, and how overflow is handled.

An async logger can format on the caller before enqueueing, or defer formatting to the backend.
Therefore, “async” by itself does not say how much work remains in the caller's latency.

## fastlog: what this repository actually does

The implementation is in [logger.hpp](../include/fastlog/logger.hpp), [ring_buffer.hpp](../include/fastlog/ring_buffer.hpp),
[clock.hpp](../include/fastlog/clock.hpp), and [formatter.hpp](../include/fastlog/formatter.hpp).

### Normal, already-registered producer call

1. `Logger::log()` performs a relaxed atomic runtime-level check.
2. `local_queue()` reads the thread-local queue pointer.
3. `enqueue()` reads the timestamp counter and calculates encoded argument sizes.
4. `SpscByteQueue::try_reserve()` checks ring space, refreshing the consumer index only when needed.
5. The producer copies a record header and argument bytes. Arithmetic values are copied as bytes;
   string-like arguments are length-prefixed and copied into the ring.
6. `commit()` publishes the new head with one release store. The backend observes it with acquire.
7. The backend decodes, formats, sorts a batch by timestamp and dispatches it to sinks.

The current record header is 40 bytes on a 64-bit target, plus an 8-byte ring record-length
header and encoded arguments. A 16-byte header was attempted and reverted because its metadata
association was incorrect. Do not claim that the current format has a 16-byte header.

The common warmed path avoids formatting, sink calls and locks. **First use by each thread is
different**: thread registration creates a queue, takes a mutex and allocates memory. Benchmark
warm-up does this before measuring. `FullPolicy::Block` also waits in the caller when full;
`Drop` returns and increments the drop counter.

### Where fastlog spends its complexity

- One SPSC ring per producer means no producer-producer queue contention.
- The single backend thread is simple but bounds total formatting and sink throughput.
- A batch timestamp sort approximates cross-thread ordering; it is not a globally exact real-time
  ordering guarantee.
- The format string is stored by pointer. A literal or static array is safe; the array-reference
  API cannot prevent a local character array from dangling before backend consumption.
- User string arguments are copied; they do not have a later lifetime requirement.
- The format language is intentionally much smaller than `{fmt}`.
- TSC timestamp ordering assumes comparable/stable counters across the relevant CPUs.

## Design comparison

| Library | Main design / caller work | Queue and backend | Formatting and data model | Strong fit | Cost or limitation |
|---|---|---|---|---|---|
| **fastlog (this repo)** | Per-thread SPSC byte ring; copy raw supported arguments and call-site pointers | One backend thread; merge ring heads/records by timestamp; Drop or Block | Tiny built-in format subset; format strings must remain alive; copied string values | Learning, portfolio demonstration, small dependency-free deployments with a deliberately narrow feature set | Much less mature and less feature-rich; first log on each thread registers; one backend can bottleneck; no validated direct competitor result yet |
| **Quill** | Per-thread SPSC queues; captures metadata, decoder and binary argument copy | One backend worker per process; can configure queue and overflow policies; backend merges timestamps with a grace period | `{fmt}`-based backend formatting; broad sink support; metrics use same async system | Production-oriented low-latency logging/metrics, rich sinks and extensibility | More library/build/configuration surface than fastlog; queues may grow/allocate depending on options; one worker is throughput limit |
| **spdlog** | General-purpose logging API; synchronous and asynchronous modes | Async loggers share a configurable thread pool/queue by default; block or overrun-oldest policy; multiple workers can reorder | Rich `{fmt}` formatting, patterns and many built-in sinks | Broad application logging, mature integrations and sink ecosystem; use sync or async according to need | Not the same design goal as deferred-format HFT logging; async queue capacity is specified in slots, and overflow choice affects semantics |
| **fmtlog** | fmt-style logging with low-latency async path | Producer queues; one thread calls `poll()`, or library starts a polling thread | Depends on `{fmt}`; supports rich formatters and custom types; offers pointer-based argument options | Rich formatting with control over when polling happens | Polling cadence/ownership is part of application design; pointer arguments require lifetime care; depends on fmt |
| **PlatformLab NanoLog** | Compile-time extraction of static log metadata; hot path records dynamic values | Runtime records compact data; formatting/decompression can happen offline | Binary log output decoded later by a separate tool | Very low runtime overhead where offline decode and build integration are acceptable | Linux-focused; binary workflow and build/preprocessor integration are less convenient for live human-readable logs |

### How to explain each one

#### fastlog versus Quill

This is the closest architectural comparison. Both use a producer-owned queue per logging thread,
copy arguments rather than fully formatting on the producer, and use one backend to format and
write. Quill's current documentation describes call-site metadata, a decoder pointer, copied
arguments, SPSC queues and timestamp-ordered backend processing. It also documents queue growth/
blocking trade-offs, explicit preallocation for first-use latency, richer sinks and metrics.

#### fastlog versus spdlog

spdlog is the general-purpose choice. It offers both synchronous and asynchronous use, compiled
or header-only integration, rich formatting, patterns and a wide sink ecosystem. Its async
configuration uses a thread pool and queue; the official wiki documents blocking and
overrun-oldest overflow choices. A single worker preserves queue order; multiple workers can
reorder after dequeue.

#### fastlog versus fmtlog

fmtlog is also an async, fmt-compatible logger. One useful design distinction is polling: by
default the application calls `fmtlog::poll()` to format and write queued data; it can instead
start a background polling thread. Only one thread may poll at a time. Its support for custom
formatters is much broader than fastlog's small built-in subset. Its documented pointer argument
option can avoid copies but transfers object-lifetime responsibility to the caller.

#### fastlog versus NanoLog

NanoLog pushes the idea of static/dynamic separation further: static message information is
extracted at compile time, runtime writes compact binary dynamic data, and a separate tool
reconstructs human-readable logs. This can move substantial work out of the runtime, but it
changes the operational workflow: logs are not ordinary text files ready to inspect.

## How to read our benchmark

The tested command was:

```powershell
build\bench_latency.exe --threads 1,2,4 --msgs 100000 --gap-ns 1000 `
  --backend-cpu -1 --first-cpu -1 --spin
```

Machine: Windows 11, Intel Core i7-12700H, 14 physical / 20 logical processors, GCC 16.2.0.
The benchmark built Release, calibrated at about 0.372 ns/tick, requested backend spin, and used
an 8 MiB ring per producer with Drop policy. CPU pinning is a no-op on this Windows implementation.
The message was `order id={} px={} qty={} side={}`. Each test included a warm-up before samples.
There were three runs; the table uses the median of those run-level p50 and p99.9 values.

Raw run-level values (p50 / p99.9, ns):

| Producers | fastlog run 1 | fastlog run 2 | fastlog run 3 | mutex run 1 | mutex run 2 | mutex run 3 |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 16 / 3256 | 18 / 4349 | 17 / 3676 | 455 / 2950 | 476 / 5237 | 458 / 2787 |
| 2 | 18 / 5804 | 18 / 3980 | 17 / 3282 | 601 / 67272 | 638 / 78175 | 592 / 81784 |
| 4 | 18 / 3484 | 19 / 3815 | 17 / 3036 | 820 / 197106 | 824 / 174194 | 821 / 173937 |

| Producers | fastlog p50 | mutex + snprintf p50 | fastlog p99.9 | mutex + snprintf p99.9 | fastlog drops |
|---:|---:|---:|---:|---:|---:|
| 1 | 17 ns | 458 ns | 3676 ns | 2950 ns | 0 |
| 2 | 18 ns | 601 ns | 3980 ns | 78175 ns | 0 |
| 4 | 18 ns | 821 ns | 3484 ns | 174194 ns | 0 |

The raw readings are shown above. These figures are from this
machine and command only. In this sample, fastlog's median caller time is much lower than this
simple synchronous comparator; tail behavior is noisy and does **not** show fastlog winning every
metric (one producer's p99.9 is higher than the synchronous baseline).

### What this benchmark does not establish

- It does not compare fastlog with Quill, fmtlog, NanoLog or a measured spdlog run.
- The mutex comparator is a small illustrative synchronous logger, not an optimized peer.
- It compares caller-call duration, not end-to-end time until the sink has written/flushed.
- It does not compare equal memory budgets: fastlog uses bytes per producer; spdlog async queues
  are commonly configured in message slots.
- It does not establish sustained throughput, message loss under overload, startup cost, compile
  time, memory use or production sink performance.
- There are no pinned/isolated cores on this Windows setup.
- The timing wrapper uses the project's TSC read rather than a fully serialized hardware timing
  sequence. Treat small nanosecond differences as measurement-sensitive.

The upstream Quill benchmark suite is a useful example of a stronger methodology: it documents
library versions, machine/compiler, queue policy, pinning, warm-up, equal message work and message
count validation. Its published figures are not comparable to this repository's measurements
because the hardware, versions and methodology differ.

### Actual state of competitor integration here

- The current benchmark always contains fastlog and the mutex+`snprintf` comparator.
- An installed spdlog package can enable a conditional `spdlog async (nb)` row. It was not found
  or measured in the Windows run above.
- The project does not provide Quill/fmtlog/NanoLog benchmark adapters. Fetching source is not
  the same as benchmarking it.

Do not say “fastlog beats Quill/spdlog/fmtlog/NanoLog” until those adapters are implemented and
the results are measured fairly on the same machine.

## A fair comparison plan

1. Pin exact library versions and compiler/build flags; use one host and one OS.
2. Use the same message shape and argument types; include a string and floating-point value.
3. Separate three modes: synchronous, async with caller formatting, async with backend formatting.
4. Use the closest equivalent null/discard sink, one backend worker, and comparable memory limits.
5. Define each queue-full policy and measure both no-drop and drop behavior separately.
6. Warm all producer threads before timing; also report first-call/thread-registration cost separately.
7. Measure log-call p50/p90/p99/p99.9/max and throughput; separately time flush and count output records.
8. Pin producer and backend threads to isolated cores on a tuned Linux host, then repeat unpinned.
9. Run at least five repetitions in randomized library order; report medians and dispersion.
10. Publish command, commit/version, CPU, OS, compiler, flags, queue sizing, warm-up and raw results.

## Primary sources

Read these upstream documents for exact release-specific details; features and defaults can change:

- [Quill overview](https://quillcpp.readthedocs.io/en/latest/overview.html) and
  [Quill benchmarks/methodology](https://quillcpp.readthedocs.io/en/latest/benchmarks.html)
- [spdlog README](https://github.com/gabime/spdlog) and
  [spdlog async logging wiki](https://github.com/gabime/spdlog/wiki/Asynchronous-logging)
- [fmtlog README](https://github.com/MengRao/fmtlog)
- [PlatformLab NanoLog README](https://github.com/PlatformLab/NanoLog)

Upstream descriptions establish design/features, not independent performance rankings.
Sources were consulted on 2026-12-08.
