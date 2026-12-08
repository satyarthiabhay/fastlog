# UML and Runtime Diagrams

These diagrams describe the current implementation in `include/fastlog/`. Core classes are in
`fastlog`; `RecordHeader` and `ThreadQueue` are in `fastlog::detail`.

## Class diagram

```mermaid
classDiagram
    direction LR
    class Logger {
      +name() const
      +level() const
      +set_level(level)
      +set_pattern(pattern)
      +add_sink(sink)
      +log(level, format, args)
      +dispatch(entry, scratch)
    }
    class Registry {
      +instance()
      +get(name)
    }
    class Backend {
      +instance()
      +register_thread()
      +flush(timeout)
      +shutdown()
    }
    class ThreadQueue {
      +q
      +policy
      +tid
      +closed
    }
    class SpscByteQueue {
      +try_reserve(bytes)
      +commit()
      +peek(length)
      +pop(length)
    }
    class Sink {
      <<interface>>
      +write(line)
      +flush()
    }
    class ConsoleSink
    class FileSink
    class RotatingFileSink
    class MemorySink
    class NullSink
    class PatternFormatter {
      +format(entry, output)
    }
    class TickClock {
      +refine()
      +to_wall_ns(ticks)
    }
    class Options
    class Entry
    class RecordHeader {
      <<detail>>
      +ticks
      +logger
      +format
      +decode
      +thread_id
      +level
    }

    Registry "1" *-- "0..*" Logger : owns
    Logger "1" *-- "1" PatternFormatter : formats with
    Logger "1" o-- "0..*" Sink : shared sinks
    Sink <|-- ConsoleSink
    Sink <|-- FileSink
    Sink <|-- RotatingFileSink
    Sink <|-- MemorySink
    Sink <|-- NullSink
    Backend --> Registry : flushes registered sinks
    Backend --> Logger : dispatches records
    Backend "1" o-- "0..*" ThreadQueue : drains
    ThreadQueue "1" *-- "1" SpscByteQueue : owns
    SpscByteQueue ..> RecordHeader : serialized record bytes
    Backend *-- TickClock : calibrates timestamps
    Backend ..> Entry : decodes and orders
    Backend ..> Options : copies at startup
```

## Log call: caller to sink

```mermaid
sequenceDiagram
    participant C as Caller thread
    participant M as Logging macro
    participant L as Logger
    participant Q as ThreadQueue and SPSC ring
    participant B as Backend
    participant F as PatternFormatter
    participant S as Sink
    C->>M: LOG_INFO or FASTLOG_INFO
    M->>L: log(level, format, arguments)
    L->>L: runtime level check
    opt first log on this thread
        L->>B: register_thread()
        B-->>Q: create and publish queue
    end
    L->>Q: reserve space and copy header/arguments
    Q-->>Q: commit with release-store
    B->>Q: peek after acquire-load
    B->>B: decode record and sort batch by ticks
    B->>L: dispatch(entry, scratch)
    L->>F: format entry
    F-->>L: formatted line
    L->>S: write(line)
```

The macro can compile away when `FASTLOG_ACTIVE_LEVEL` excludes its level. First-use thread
registration is a cold path; subsequent calls use the registered thread's queue.

## Flush handshake

```mermaid
sequenceDiagram
    participant C as Caller
    participant B as Backend
    participant R as Producer rings
    participant S as Registered sinks
    C->>B: flush(timeout)
    B->>B: flush_req.fetch_add(acq_rel)
    loop until requested generation completes
        B->>R: drain available records
        B->>B: decode and dispatch records
        B->>S: flush sinks after rings are empty
        B->>B: flush_done.store(release)
        C->>B: flush_done.load(acquire)
    end
    B-->>C: true, or false on timeout
```

## Thread registration and retirement

```mermaid
sequenceDiagram
    participant P as Producer thread
    participant TLS as Thread-local handle
    participant B as Backend
    participant Q as ThreadQueue
    P->>TLS: first local_queue() call
    TLS->>B: register_thread()
    B->>Q: allocate queue and add to pending list
    B-->>TLS: shared queue handle
    P->>Q: log and commit records
    P-->>TLS: thread exits
    TLS->>Q: closed.store(release)
    B->>Q: closed.load(acquire), then drain
    B->>B: retire queue after it is closed and empty
```

## Ring occupancy and wrap

```mermaid
stateDiagram-v2
    [*] --> Empty
    Empty --> Partial: producer commits a record
    Partial --> Partial: producer commits / consumer pops
    Partial --> Full: insufficient free bytes for reservation
    Full --> Partial: consumer releases space
    Partial --> Empty: consumer drains the last record
    Partial --> Partial: wrap marker, then continue at buffer start
```

`Full` is a failed-reservation condition, not a stored queue state. Wrap is handled by padding
the end of the byte ring and restarting the record at offset zero.

## Backend lifecycle

```mermaid
stateDiagram-v2
    [*] --> Starting
    Starting --> Running: backend thread starts
    Running --> Idle: no records in a drain pass
    Idle --> Running: record or flush request observed
    Running --> Stopping: shutdown requested and queues drained
    Stopping --> Stopped: backend thread exits
    Stopped --> [*]
```

## Components and deployment

```mermaid
flowchart LR
    subgraph App["Application threads"]
        P1["Producer 1"]
        P2["Producer 2"]
        P3["Producer N"]
    end
    subgraph Queues["Process memory"]
        Q1["SPSC ring 1"]
        Q2["SPSC ring 2"]
        Q3["SPSC ring N"]
        Reg["Logger registry"]
    end
    subgraph Worker["One backend thread (optionally pinned on Linux)"]
        B["Drain, decode, timestamp-merge"]
        F["Pattern formatter via Logger"]
    end
    subgraph Outputs["Configured sinks"]
        C["Console"]
        File["File / rotating file"]
        Custom["Memory / null / custom"]
    end
    P1 --> Q1
    P2 --> Q2
    P3 --> Q3
    Q1 --> B
    Q2 --> B
    Q3 --> B
    Reg --> F
    B --> F
    F --> C
    F --> File
    F --> Custom
```

Thread pinning is optional and platform-dependent. The diagram does not imply isolated CPU cores
or a global real-time ordering guarantee.
