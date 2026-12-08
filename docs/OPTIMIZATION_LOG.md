# Optimization Experiment Log

All measurements use `docs/baseline.txt` and the command recorded there.
Runs are compared by median p50 and p99.9 across five repetitions. A change is kept only
when it improves a metric without a comparable regression.

## E1 - Shrink record header

- Hypothesis: storing logger, format, level and decode function in static per-call-site metadata could reduce record bytes.
- Before: `RecordHeader` is 40 bytes: ticks, logger pointer, format pointer, decode pointer, thread id, level and padding.
- Experiment: replace the header with 16 bytes plus static metadata.
- Result: reverted. A static metadata slot keyed only by argument-type template was shared by distinct format strings, causing wrong format dispatch.
- Rationale: correctness wins; an optimization that changes format-string ownership semantics is not acceptable.
- Evidence: existing suite failures in escaped strings and independent logger/no-argument cases.

## E2 - Pointer strings

- Hypothesis: pointer-only string literals avoid ring copies.
- Result: deferred. String arguments are currently length-prefixed and copied.
- Rationale: without compiler-enforced lifetime and value-category tagging, pointer storage introduces lifetime and data-race risks. Copying is simple and lossless.

## E3 - Cached reserve/commit

- Result: kept in baseline. `try_reserve` checks `tail_cache_` and refreshes `tail_` only when needed. `commit` is one `release` store.
- Evidence: ring unit and stress tests pass; benchmark p50 remained stable at 16-17 ns.

## E4 - Prefault ring

- Result: not changed. Construction currently allocates ring pages lazily. The benchmark warm-up touches code and queues but does not add OS-specific prefaulting.
- Rationale: portable prefaulting would be platform-specific and is optional for Linux deployments.

## E5 - Packed fixed-size arguments

- Result: deferred. Fixed arguments are copied as individual fields rather than one packed struct.
- Rationale: template packing may introduce aliasing/endianness complexity and was not measured to improve caller latency safely.

## E6 - Assembly fast path

- Result: not changed. The logger uses `FASTLOG_UNLIKELY` for first-thread queue initialization and queue-full checks.
- Rationale: no assembly/Compiler Explorer comparison has been added. Replacing with assumptions would violate the measurement rule.

## E7 - Batch backend I/O

- Result: partially kept. The backend drains a batch, stable-sorts records, formats scratch text, and dispatches sinks. There is no `writev` or I/O buffer pool yet.
- Rationale: per-sink `std::FILE` buffering already batches through stdio, but a record is not allocated separately.

## E8 - Timestamp source

- Result: kept. x86 uses `__rdtsc`; non-x86 uses `steady_clock`.
- Rationale: no isolated, measured `rdtscp` or `lfence;rdtsc` Windows/Linux comparison is available. `rdtsc` is the existing low-overhead TSC source.

## Post-change benchmark

The post-core-change benchmark median was 16 ns p50:

| Threads | p50 median | p99.9 median |
|---|---:|---:|
| 1 | 16 ns | 944 ns |
| 2 | 16 ns | 1083 ns |
| 4 | 17 ns | 946 ns |

The p50 values are lower by 1 ns from the original baseline, but the experiment did not change the hot caller path.
This is treated as run noise, not as an optimization claim. Raw values are in the benchmark output
recorded during Phase 1.
