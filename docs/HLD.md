# High-Level Design

## Goals

- Move caller work to a bounded, per-thread ring: level check, ring check, argument copy, timestamp
  and one atomic release store.
- Preserve per-thread FIFO and provide a best-effort global timestamp merge.
- Keep the public API header-only, C++20, dependency-free and usable in three lines.
- Provide drop/block backpressure, named loggers, sinks, patterns and optional CPU pinning.

## Non-goals

- Exactly-once durable delivery across process crash or power loss.
- Cross-thread total real-time ordering from concurrently observed calls.
- General-purpose reflection or arbitrary custom argument serialization.
- A replacement for system logging/security audit infrastructure.

## Functional requirements

- `Logger` exposes trace through fatal methods and runtime levels.
- The backend decodes and formats one record per call-site function pointer.
- Console, file, rotating-file, memory and null sinks are supported.
- `flush` waits for queued work; `shutdown` stops the backend.
- A ring-full drop or block policy is selected before logging starts.

## Non-functional requirements

- Caller hot path has no locks, heap allocation, virtual calls, formatting, exceptions or syscalls.
- Per-thread ring capacity is bounded and all arguments must fit after encoding.
- Memory and atomic access are C++20-defined, with no data races or volatile synchronization.
- Large tests and benchmark runs must report only measured machine values.

## Context

```mermaid
flowchart LR
    App[Trading application threads] --> API[fastlog macros/API]
    API --> Rings[Per-thread SPSC rings]
    Rings --> Backend[One backend thread]
    Backend --> Pattern[Pattern + format decoder]
    Pattern --> Sinks[Console/File/Rotating/Custom]
    App --> Registry[Logger registry]
    Registry --> Backend
```

## Components

- `fastlog::Logger`: level, pattern, sink list and backend dispatch.
- `fastlog::Registry`: on-demand named logger lookup.
- `fastlog::detail::ThreadQueue`: per-thread ring, policy and thread id.
- `fastlog::SpscByteQueue`: bounded byte ring with 64-byte aligned head/tail.
- `fastlog::Backend`: registration, draining, timestamp merge and flush handshakes.
- `fastlog::PatternFormatter`: pattern and wall-clock formatting.
- `fastlog::Sink`: virtual sink interface used on the backend thread.

## One log call

```mermaid
sequenceDiagram
    participant C as Caller
    participant L as Logger
    participant R as ThreadQueue
    participant B as Backend
    participant S as Sink
    C->>L: macro/log call
    L->>L: runtime level check
    L->>R: reserve, copy timestamp/args
    R-->>R: release store head
    B->>R: acquire head, peek record
    B->>B: decode arguments and format
    B->>S: dispatch formatted line
```

## Threading model

Each logging thread owns one producer ring and is registered at first use. Exactly one backend thread
consumes rings. Configuration and registry operations use mutexes outside the caller hot path. The
producer never modifies consumer-owned state and the consumer never modifies producer-owned state
except through atomic indices.

## Deployment/tuning

- Linux: pin producer threads and backend with `taskset`, isolated cores and IRQ affinity.
- Linux: `isolcpus`, `nohz_full`, NUMA locality and huge/transparent pages are system tuning, not library correctness.
- Windows/macOS: CPU pinning is currently a no-op or platform guard.
- Use spin mode only when the dedicated core is acceptable.
- Use block policy for tests, durability-sensitive offline work or when no loss is acceptable.

## Failure modes

| Failure | Handling |
|---|---|
| Ring full/drop | Increment dropped counter and return; caller never blocks |
| Ring full/block | Spin in the caller until tail advances |
| Thread exit | Mark ring closed; backend drains before retirement |
| `flush` timeout | Return false; work may remain queued |
| Shutdown | Set stop flag, join backend, drain pass behavior completes |
| Crash | Best-effort signal handler calls bounded flush, then restores/raises the signal |
| Sink failure | Constructor I/O throws; runtime write failures follow sink implementation |
| Clock issue | Non-x86 uses steady clock; TSC calibration may degrade if invariance assumptions are false |
| Ring allocation failure | Constructor throws; allocation is outside the logging hot path |

## Alternatives

| Design | Trade-off |
|---|---|
| Mutex queue | Simple, but caller lock contention and syscalls dominate tail latency |
| Shared MPSC ring | Supports arbitrary producers, but needs tickets/CAS and is slower/no simpler |
| Shared MPMC ring | High throughput, but larger cache churn and reclamation complexity |
| Sync logging | Predictable call order, but I/O in caller |
| Per-thread ring | Low contention and FIFO, but global ordering is best-effort |
