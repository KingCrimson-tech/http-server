# Benchmark Results

## System

```
Date: 2026-12-23T07:49:18.318Z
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
| cpp | `/json` | 100 | 54,192 | 1.86 | 1.00 | 4.00 | 12 | 0 | 0 |
| cpp-multi | `/json` | 100 | 53,669 | 1.92 | 1.00 | 4.00 | 12 | 0 | 0 |
| cpp | `/json` | 200 | 52,997 | 3.26 | 3.00 | 5.00 | 17 | 0 | 0 |
| cpp-multi | `/json` | 200 | 52,923 | 3.30 | 3.00 | 5.00 | 15 | 0 | 0 |
| cpp | `/static/index.html` | 10 | 41,360 | 1.14 | 1.00 | 5.00 | 5 | 0 | 0 |
| cpp-multi | `/static/index.html` | 10 | 50,576 | 1.14 | 1.00 | 4.00 | 6 | 0 | 0 |
| cpp | `/static/index.html` | 100 | 41,104 | 2.43 | 2.00 | 5.00 | 13 | 0 | 0 |
| cpp-multi | `/static/index.html` | 100 | 50,085 | 2.23 | 2.00 | 5.00 | 12 | 0 | 0 |
| cpp | `/static/index.html` | 200 | 41,040 | 4.29 | 4.00 | 7.00 | 16 | 0 | 0 |
| cpp-multi | `/static/index.html` | 200 | 48,539 | 3.69 | 4.00 | 5.00 | 17 | 0 | 0 |

## Notes

- `cpp` uses 1 reactor thread; `cpp-multi` uses SO_REUSEPORT with one epoll reactor per logical core.
- Routes: `/json` (no disk I/O) and `/static/index.html` (cached static file).
- `req/s` is requests per second; latency values are in milliseconds.
- Errors / non-2xx are absolute counts.
