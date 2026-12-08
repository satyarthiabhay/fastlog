# Low-Level Design

## Ring layout

`SpscByteQueue` contains:

| Field | Ownership | Ordering |
|---|---|---|
| `head_` | Producer writes | `release` publish, consumer `acquire` refresh |
| `tail_` | Consumer writes | `release` publish, producer `acquire` refresh |
| `tail_cache_` | Producer private | not atomic |
| `head_cache_` | Consumer private | not atomic |
| `buf_` | Shared bytes | producer before `release`; consumer after `acquire` |

Head and tail are in separate `alignas(64)` cache lines.

## Record layout

Record bytes begin after the 8-byte ring record length:

| Offset | Size | Field |
|---|---:|---|
| 0 | 8 | `rdtsc` ticks |
| 8 | 8 | `Logger*` |
| 16 | 8 | format-string pointer |
| 24 | 8 | decode function pointer |
| 32 | 4 | thread id |
| 36 | 1 | level |
| 37 | 3 | reserved |
| 40 | varies | encoded arguments |

The ring buffer reserves a padded 8-byte-aligned record. Strings use `[u32 length][bytes]`.
Arithmetic values use `memcpy` of their native in-memory representation. The backend's decode
function only treats these bytes according to its instantiated C++ argument types.

## Ring invariants

- Head/producer position may advance only on the producer thread.
- Tail/consumer position may advance only on the consumer thread.
- No payload read may occur before the consumer observes a `head_` release/acquire pair.
- `kPad` at the end of a ring marks wrap-around.
- Payload lengths are aligned to 8 bytes.
- A reservation is pending until `commit`.

## Atomic ordering

`head_`:
- Producer loads relaxed as its private index.
- Producer stores release in `commit`, publishing payload and the new head.
- Consumer loads acquire to refresh `head_cache_`; this acquire synchronizes with the matching release.

`tail_`:
- Consumer loads relaxed as private state.
- Consumer stores release after a successful pop.
- Producer loads acquire only when a reserve looks full.

The producer payload copy is before `head_.store(release)`. The consumer sees that payload after
`head_.load(acquire)`. The consumer tail release and producer tail acquire make room visible.

Weakened head/tail ordering or removing the acquire/release pair can allow reading uninitialized
payload or stale ring occupancy. Plain relaxed stores do not provide publication.

## Wrap and padding

If a record would straddle the ring end, the producer writes `kPad` and reserves from byte zero.
The ring length field remains the ring's 8-byte record length; the consumer sees `kPad`, advances
tail to the end and restarts at index zero.

## Thread registration

A constant-initialised `thread_local` pointer points to a `ThreadHandle`. Construction registers
a `ThreadQueue` and destruction sets `closed`. The backend reads `closed` before draining. It
retires a queue only after it is closed and fully drained.

## Flush protocol

`flush()` increments `flush_req_`, waits on `flush_done_` acquire, and observes the backend running
state. The backend drains queues, dispatches dirty records, flushes sinks, then publishes
`flush_done_.store(release)`. In-flight completion is allowed to be conservative, never premature.

## Argument encoding

- Encodable arithmetic types use `sizeof(D<T>)` and `memcpy`.
- String-like values use 4 bytes length plus payload bytes.
- The API accepts a character array reference rather than a runtime `const char*`; literals are
  the intended use. This type constraint does not prove static lifetime: a local character array
  can still dangle before backend consumption, so callers must use a string literal or static storage.
- The backend decode function is instantiated for the argument type pack.

## Timestamp

On x86 the hot path reads `__rdtsc`. The backend samples wall/steady clocks and a tick offset,
then refines `ticks -> ns` continuously. Non-x86 falls back to `steady_clock` ticks.
Invariant TSC and stable frequency are assumptions; calibrated output may be inaccurate on CPUs
that migrate clocks or change frequency without invariant-TSC support.

## Complexity

| Operation | Caller complexity |
|---|---|
| Level check | O(1), atomic relaxed load |
| Reserve | O(1), occasional one atomic acquire |
| Argument copy | O(sum encoded argument bytes) |
| Commit | O(1), one atomic release |
| Flush | O(wait for backend), not hot-path |

## Cache analysis

Head/tail alignment avoids producer/consumer false sharing. The ring producer still pays for payload
bytes and for atomic head cache-line updates. Consumer tail updates are one-way releases. The backend
batch sort reads logger pointers and entries sequentially, trading memory for timestamp merge.
