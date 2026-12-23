# Raw HTTP/1.1 Server in C++20

An HTTP/1.1 server built from scratch on POSIX TCP sockets — no framework, no
external libraries. A per-core `epoll` reactor pool shares the listening port
via `SO_REUSEPORT`, running a hand-written incremental request parser and router.

```
                    SO_REUSEPORT (kernel load-balances accepts)
                                  │
                ┌─────────────────┼─────────────────┐
                ▼                 ▼                 ▼
        ┌───────────────┐ ┌───────────────┐ ┌───────────────┐
        │ reactor #0    │ │ reactor #1    │ │ reactor #N    │
        │ own epoll fd  │ │ own epoll fd  │ │ own epoll fd  │
        │ own listen fd │ │ own listen fd │ │ own listen fd │
        └───────┬───────┘ └───────┬───────┘ └───────┬───────┘
                │                 │                 │
        ┌───────▼─────────────────▼─────────────────▼───────┐
        │ per-connection state (single thread, lock-free):  │
        │   Parser (state machine) → Router → out buffer    │
        │   EPOLLIN / EPOLLOUT / EPOLLRDHUP, TCP_NODELAY    │
        └───────────────────────────────────────────────────┘
```

## Features

- **Incremental HTTP/1.1 parser** (`src/parser.cpp`): cursor-based state machine
  (`RequestLine → Headers → Body`), handles partial reads, pipelining, and
  persistent connections with buffer compaction.
- **Resource & security limits**: request-line/header/body/buffer caps, header
  count cap, duplicate `Content-Length` rejection, control-character validation,
  HTTP version checks, and header/keep-alive timeouts (Slowloris protection).
- **Router** (`src/router.cpp`): `/`, `/json`, `/health`, `/echo`, `/metrics`,
  and `/static/*` with method checking, `Allow` headers, `HEAD` body suppression,
  percent-decoding, MIME detection, path-traversal protection, and a per-reactor
  mtime-validated static file cache.
- **Non-blocking I/O**: `epoll` with `EPOLLOUT` arming on partial writes,
  `accept4`, `SOCK_NONBLOCK | SOCK_CLOEXEC`, `TCP_NODELAY`, cached RFC 1123
  `Date` header, and graceful `SIGTERM`/`SIGINT` draining.
- **No raw `new`/`delete`**: RAII throughout; builds clean with
  `-Wall -Wextra -Wpedantic -Werror` and optional ASan/UBSan.

## Build

```bash
make -j                  # builds http_server, http_tests, http_integration_tests
# or with CMake:
cmake -S . -B build && cmake --build build

make SANITIZE=1          # ASan + UBSan build (requires libasan/libubsan)
```

## Run

```bash
./http_server                       # 0.0.0.0:3000, threads = hardware concurrency
PORT=8080 THREADS=4 ./http_server   # override via environment

curl http://localhost:3000/json
curl -X POST -d 'hello' http://localhost:3000/echo
curl -I http://localhost:3000/static/index.html
```

Environment variables: `HOST`, `PORT`, `THREADS`, `STATIC_DIR`,
`MAX_BUFFER_SIZE`, `MAX_HEADER_SIZE`, `MAX_HEADER_COUNT`, `MAX_BODY_SIZE`,
`MAX_REQUEST_LINE`, `MAX_REQUESTS_PER_CONNECTION`, `MAX_STATIC_FILE_SIZE`,
`HEADER_TIMEOUT_MS`, `KEEP_ALIVE_TIMEOUT_MS`, `SHUTDOWN_TIMEOUT_MS`.

## Test

```bash
make test                # 82 unit checks + 37 end-to-end TCP checks
ctest --test-dir build --output-on-failure
```

Unit tests cover the parser state machine, limits, error codes, URL decoding,
header serialization, and router. Integration tests spawn the real binary and
exercise keep-alive, pipelining, fragmented reads, `HEAD`, static files,
traversal protection, error responses, 40 concurrent clients, and `SIGTERM`
shutdown.

## Benchmark

Uses `autocannon` from the sibling `../http-server-js-raw` project for an
apples-to-apples comparison against the Node.js from-scratch server and
`node:http`:

```bash
node bench/bench.mjs
# shorter run:
DURATION_MS=3000 WARMUP_MS=500 REPS=2 node bench/bench.mjs
```

See `results/benchmark.md` for the full table (throughput, p50/p99 latency,
errors across 10/100/200 connections on `/json` and `/static/index.html`).

## Resume line

> - Built an **HTTP/1.1 server from scratch in C++20** on POSIX TCP sockets using `epoll` per reactor thread with `SO_REUSEPORT`, implementing the request parser, response writer, and router without any web framework.
> - Implemented a **streaming request parser** that handles partial reads, pipelined requests, and persistent connections, enforcing header/body size limits, read timeouts, and path-traversal protection for static file serving.
> - Benchmarked with `autocannon` at 200 concurrent connections, achieving **52,997 requests/second** with **5 ms p99 latency** and a **0% error rate**.
