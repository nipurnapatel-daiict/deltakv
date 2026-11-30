# DeltaKV

**An event-driven, crash-safe in-memory Key-Value Store built from scratch in modern C++17.**

DeltaKV is a zero-dependency, Redis-inspired storage engine communicating over raw Linux TCP sockets. It combines a single-threaded `poll()` event loop with non-blocking `POLLOUT` write queues, a compressed **Radix Tree (Patricia Trie)** with \(O(1)\) LRU eviction, lazy + periodic TTL expiration, and a binary **Append-Only Log (AOL)** with atomic log compaction.

---

## 📊 Performance Benchmarks

Measured across `50,000` sequential TCP round-trips and `100,000` pipelined requests (`batch = 100`) with synchronous OS-level AOL `.flush()` durability enabled on every write (2-vCPU Linux, `g++ -O3`, `TCP_NODELAY`):

| Metric | Result (Peak / Range) | Architectural Driver |
| :--- | :--- | :--- |
| **Pipelined GET Throughput** | **76,436 req/sec** (`~74k–76.4k`) | Zero disk I/O + `TCP_NODELAY` + non-blocking `POLLOUT` queues |
| **Pipelined SET Throughput** | **14,086 req/sec** | Synchronous binary AOL `.flush()` per write for crash durability |
| **Sequential Throughput** | **12,755 req/sec** (`11.7k–12.8k`) | Single-threaded `poll()` loop over loopback TCP |
| **GET Latency (p50 / p95 / p99)** | **37.25 µs / 51.28 µs / 71.02 µs** | Zero disk I/O + Radix path compression + zero-copy parsing |
| **SET Latency (p50 / p95 / p99)** | **99.66 µs / 160.90 µs / 319.90 µs** | Sequential binary WAL append + immediate `.flush()` durability |
| **Radix Node Compression** | **1,002 nodes** for 1,000 keys (`23,780` chars) | **~95.8% node reduction** vs. standard character-by-character Trie |

### Kernel-Level Optimization Case Study: Eliminating the 40ms Nagle / Delayed-ACK Stall
During pipelined batch testing (`100` commands ≈ `3.3 KB` per batch, exceeding a single `1,460 B` Ethernet MSS), throughput initially plateaued at **~2,438 req/sec** due to a classic TCP protocol interaction:
1. **Nagle's Algorithm (Sender)** held back the final partial TCP segment awaiting an ACK for earlier packets in the batch.
2. **TCP Delayed ACK (Receiver)** waited **40 ms** before sending a standalone ACK, hoping to piggyback it on the server's response.
3. **Result:** A 40 ms stall on every batch (`100 reqs / 0.041 s ≈ 2,438 req/sec`).

**Fix:** Enabling `TCP_NODELAY` (`IPPROTO_TCP`) on client and server sockets alongside non-blocking `POLLOUT` write queues eliminated the 40 ms kernel holdback—boosting pipelined `GET` throughput **31.4x** from **2,436 req/sec** to **76,436 req/sec**, while pipelined `SET` throughput (`14,086 req/sec`) reflects the physical cost of synchronous per-write AOL `.flush()` durability.

---

## System Architecture

```mermaid
flowchart TB
    Client["<b>Concurrent TCP Clients</b><br/>(nc / App / Benchmark)"]

    subgraph Server["DeltaKV Single-Threaded Event Loop (C++17)"]
        direction TB
        Gateway["<b>NetworkGateway</b><br/>Linux poll() + Non-Blocking POLLOUT Queues"]
        Parser["<b>ProtocolParser</b><br/>Zero-Copy std::string_view Slices"]
        Router["<b>Command Router</b><br/>(main.cpp)"]

        subgraph Core["Persistence & In-Memory Storage"]
            direction TB
            WAL[("<b>DiskLogger</b><br/>Binary AOL + Atomic Compaction")]
            Engine[("<b>StorageEngine</b><br/>Compressed Radix Tree + O(1) LRU + Dual-TTL")]
        end

        Gateway -- "Delimited Line Frame" --> Parser
        Parser -- "ParsedCommand" --> Router
        Router -- "1. Append WAL / Compact" --> WAL
        Router -- "2. Mutate / Query / Expire" --> Engine
        Gateway -. "100ms onTick() Sweep" .-> Engine
    end

    Client -- "TCP Stream (Pipelined Commands)" --> Gateway
    Gateway -- "Buffered CRLF Responses" --> Client

    classDef client fill:#1e293b,stroke:#38bdf8,stroke-width:2px,color:#f8fafc
    classDef net fill:#0f172a,stroke:#818cf8,stroke-width:2px,color:#f8fafc
    classDef storage fill:#064e3b,stroke:#34d399,stroke-width:2px,color:#ecfdf5

    class Client client
    class Gateway,Parser,Router net
    class WAL,Engine storage
```

### Core Engineering Highlights
1. **Non-Blocking Event-Driven Networking (`NetworkGateway`):**
   - Uses a single-threaded POSIX `poll()` event loop with per-client read buffers and asynchronous `write_buffers_`.
   - Dynamically toggles `POLLOUT` interest only when outgoing bytes are queued, preventing slow consumers from blocking other clients while maintaining 0% idle CPU usage.
2. **Compressed Radix Tree (`StorageEngine`):**
   - Stores edge substrings (`std::string edge_label`) instead of single characters, splitting edges dynamically on divergence and re-merging single-child chains on deletion.
   - Supports $O(P + K)$ **`PREFIX`** queries directly over subtrees—avoiding full $O(N)$ table scans required by hash maps (`std::unordered_map`).
3. **Bounded Memory via $O(1)$ LRU Eviction & Dual-Mode TTL:**
   - **Memory Cap (`max_keys`):** Tracks access recency via `std::list::splice` + iterator map in $O(1)$ without heap allocations on `GET` hits. Evictions are logged to the AOL so disk and RAM states stay synchronized.
   - **Key Expiration (`EXPIRE` / `TTL`):** Combines **lazy deletion** on read with **active periodic sweeps** driven by a `100ms` `poll()` timeout—eliminating background threads and mutex contention.
4. **Crash-Safe Binary Append-Only Log & Atomic Compaction (`DiskLogger`):**
   - Length-prefixed binary records (`[OpCode][KeyLen][Key][ValLen][Value]`) protect against arbitrary whitespace/newlines and cleanly ignore truncated tail records after hard crashes (`SIGKILL` / power loss).
   - **`COMPACT`** exports live keys to a temporary file and executes an atomic POSIX `std::rename()` to reclaim disk space without risking data loss mid-rewrite.
5. **Zero-Copy Protocol Parsing (`ProtocolParser`):**
   - Uses `std::string_view` over per-client socket buffers to decode commands with zero heap allocations on the hot path.

---

## Supported Commands

| Command | Syntax | Description |
| :--- | :--- | :--- |
| **`SET`** | `SET <key> <value>` | Stores key-value pair (supports spaces in values) and persists to AOL. |
| **`GET`** | `GET <key>` | Retrieves value or `(nil)` if missing/expired; updates LRU recency. |
| **`DEL`** | `DEL <key>` | Deletes key, re-compresses Radix branch, and logs deletion to AOL. |
| **`PREFIX`** | `PREFIX <prefix>` | Returns all active keys matching `<prefix>` via Radix subtree traversal. |
| **`EXPIRE`** | `EXPIRE <key> <sec>` | Sets a relative time-to-live in seconds (`1` if set, `0` if missing). |
| **`TTL`** | `TTL <key>` | Returns remaining TTL in seconds (`-1` if persistent, `-2` if missing). |
| **`COMPACT`** | `COMPACT` | Atomically rewrites the AOL file to reclaim disk space from stale entries. |

---

## Quick Start

### Build & Run Locally (CMake + C++17)
```bash
cmake -B build && cmake --build build

# Start server: ./build/deltakv_server [port] [aol_path] [max_keys]
./build/deltakv_server 8080 deltakv.aol 100000
```

### Run Benchmark & Verification Harness
```bash
# With deltakv_server running on port 8080:
./build/benchmark_harness
```

### Run via Docker (Multi-Stage Build)
```bash
docker build -t deltakv:latest .
docker run -p 8080:8080 -v deltakv_data:/data deltakv:latest
```

### Interactive Client Session (`nc`)
```bash
nc localhost 8080
SET user:101 Rahul
SET user:102 Priya
PREFIX user:10
EXPIRE user:101 10
TTL user:101
COMPACT
```

---

## Design Trade-offs & Future Roadmap
- **`poll()` vs. `epoll()`:** DeltaKV uses POSIX `poll()` for clean cross-platform readability and predictable behavior under moderate concurrency. Scaling beyond ~10,000 simultaneous idle connections would motivate migrating `NetworkGateway` to Linux edge-triggered `epoll()` ($O(1)$ readiness notification vs. $O(N)$ descriptor scanning).
- **Group Commit (`fsync` batching):** Currently flushes every write to OS buffers immediately for strong durability; batching writes across event-loop ticks would trade microsecond durability windows for higher write throughput.
