# Benchmark Results

## System

```
Date: 2026-12-23T07:49:18.318Z
Node: v24.19.0
g++: g++ (GCC) 16.2.1 20261029 (Red Hat 16.2.1-3)
CPU: AMD Ryzen 5 5600H with Radeon Graphics (12 logical cores)
RAM: 14.9 GiB
OS: linux 7.3.10-300.fc45.x86_64
Duration: 3s/run, 0.5s warm-up, 2 reps (median)
C++ reactor threads (cpp): 1, (cpp-multi): 12
```

## Results

| Server | Route | Connections | Req/s (median) | Avg ms | p50 ms | p99 ms | Max ms | Errors | Non-2xx |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| cpp | `/json` | 10 | 54,459 | 1.14 | 1.00 | 5.00 | 8 | 0 | 0 |
| cpp-multi | `/json` | 10 | 53,531 | 1.14 | 1.00 | 5.00 | 6 | 0 | 0 |
| from-scratch | `/json` | 10 | 39,867 | 1.16 | 1.00 | 5.00 | 6 | 0 | 0 |
| node:http | `/json` | 10 | 31,640 | 0.01 | 0.00 | 0.00 | 1 | 0 | 0 |
| cpp | `/json` | 100 | 54,192 | 1.86 | 1.00 | 4.00 | 12 | 0 | 0 |
| cpp-multi | `/json` | 100 | 53,669 | 1.92 | 1.00 | 4.00 | 12 | 0 | 0 |
| from-scratch | `/json` | 100 | 40,272 | 2.49 | 2.00 | 5.00 | 102 | 0 | 0 |
| node:http | `/json` | 100 | 31,960 | 2.95 | 3.00 | 3.00 | 13 | 0 | 0 |
| cpp | `/json` | 200 | 52,997 | 3.26 | 3.00 | 5.00 | 17 | 0 | 0 |
| cpp-multi | `/json` | 200 | 52,923 | 3.30 | 3.00 | 5.00 | 15 | 0 | 0 |
| from-scratch | `/json` | 200 | 38,331 | 4.88 | 5.00 | 7.00 | 461 | 0 | 0 |
| node:http | `/json` | 200 | 30,456 | 6.30 | 6.00 | 8.00 | 17 | 0 | 0 |
| cpp | `/static/index.html` | 10 | 41,360 | 1.14 | 1.00 | 5.00 | 5 | 0 | 0 |
| cpp-multi | `/static/index.html` | 10 | 50,576 | 1.14 | 1.00 | 4.00 | 6 | 0 | 0 |
| from-scratch | `/static/index.html` | 10 | 13,052 | 1.37 | 1.00 | 5.00 | 8 | 0 | 0 |
| node:http | `/static/index.html` | 10 | 17,544 | 0.06 | 0.00 | 1.00 | 4 | 0 | 0 |
| cpp | `/static/index.html` | 100 | 41,104 | 2.43 | 2.00 | 5.00 | 13 | 0 | 0 |
| cpp-multi | `/static/index.html` | 100 | 50,085 | 2.23 | 2.00 | 5.00 | 12 | 0 | 0 |
| from-scratch | `/static/index.html` | 100 | 14,703 | 6.24 | 6.00 | 10.00 | 82 | 0 | 0 |
| node:http | `/static/index.html` | 100 | 18,323 | 4.95 | 4.00 | 9.00 | 24 | 0 | 0 |
| cpp | `/static/index.html` | 200 | 41,040 | 4.29 | 4.00 | 7.00 | 16 | 0 | 0 |
| cpp-multi | `/static/index.html` | 200 | 48,539 | 3.69 | 4.00 | 5.00 | 17 | 0 | 0 |
| from-scratch | `/static/index.html` | 200 | 14,047 | 13.77 | 13.00 | 20.00 | 381 | 0 | 0 |
| node:http | `/static/index.html` | 200 | 16,349 | 14.40 | 14.00 | 24.00 | 31 | 0 | 0 |

## Notes

- `cpp` uses 1 reactor thread; `cpp-multi` uses SO_REUSEPORT with one epoll reactor per logical core; Node servers use 1 worker for a fair single-core comparison.
- Routes: `/json` (no disk I/O) and `/static/index.html` (cached static file).
- `req/s` is requests per second; latency values are in milliseconds.
- Errors / non-2xx are absolute counts reported by autocannon.
