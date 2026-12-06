# netpulse-probe

[![CI](https://github.com/FrizenSQD/netpulse-probe/actions/workflows/ci.yml/badge.svg)](https://github.com/FrizenSQD/netpulse-probe/actions/workflows/ci.yml)
[![Language: C17](https://img.shields.io/badge/C-17-blue.svg)](https://en.cppreference.com/w/c/17)
[![Dependencies: Zero](https://img.shields.io/badge/dependencies-zero-brightgreen.svg)](#architecture)
[![License: MIT](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)

**Ultra-fast, zero-dependency native C17 CLI for network, CDN, and VPN diagnostics.**
Measures DNS resolution time, TCP `connect()` RTT, optional HTTP `HEAD` TTFB, RFC-3550-style jitter, probe loss, and `p50`/`p95`/`p99` percentiles — rendered with ANSI-colored Unicode sparklines or exported to JSON/CSV.

---

## Why `netpulse-probe` in 2026?

Traditional `ping` relies on ICMP Echo, which is frequently dropped, rate-limited, or routed differently from real application traffic across modern cloud VPCs, WireGuard/VLESS/Amnezia VPN tunnels, and edge CDNs. Meanwhile, heavy runtime-based monitoring scripts add startup overhead and dependency churn.

`netpulse-probe` compiles into a single tiny native binary with **zero external libraries**, measuring the exact TCP/HTTP connection path your apps actually use — giving you tail latency (`p95`/`p99`), consecutive jitter, health grades (`A+`–`F`), and machine-readable JSON/CSV output in milliseconds.

---

## Features

- **Zero dependencies**: Pure ISO C17 using native OS sockets (Winsock2 + `QueryPerformanceCounter` on Windows; POSIX sockets + `clock_gettime` on Linux/macOS).
- **Multi-stage latency timing**:
  - DNS lookup timing via `getaddrinfo()` with automatic IPv4/IPv6 fallback across returned addresses.
  - Non-blocking TCP handshake RTT with strict timeout control (`select()` + `SO_ERROR`).
  - Optional plain HTTP/1.1 `HEAD` mode (`--http`, `--path`) measuring Time-To-First-Byte (TTFB) and HTTP status codes.
- **Actionable statistics & health grading**:
  - `min`, `max`, `mean`, `stddev`, RFC-3550-inspired consecutive delta `jitter`, `loss%`, and linearly interpolated `p50` / `p95` / `p99`.
  - Automatic health grades (`A+`, `A`, `B`, `C`, `D`, `F`) factoring in probe loss, tail latency, and jitter.
- **Visual sparklines in the terminal**:
  - Unicode block sparklines (`▁▂▃▄▅▆▇█` with `×` loss markers) and `--ascii` fallback (`_.-:=+*#` / `x`).
  - ANSI latency color coding (`<40ms` green, `40–120ms` yellow, `>120ms` red) with automatic `NO_COLOR` and non-TTY detection.
- **One-command diagnostic presets**:
  - `--preset global` (`1.1.1.1:443`, `8.8.8.8:443`, `9.9.9.9:443`, `github.com:443`, `cloudflare.com:443`)
  - `--preset dns` (`1.1.1.1`, `1.0.0.1`, `8.8.8.8`, `8.8.4.4`, `9.9.9.9` on `:443`)
  - `--preset dev` (`github.com`, `registry.npmjs.org`, `pypi.org`, `crates.io` on `:443`)
- **CI & observability ready**:
  - RFC-8259 escaped JSON (`--json`) and RFC-4180 escaped CSV (`--csv`) export to `stdout` or file (`--out`).
  - Non-zero exit code (`1`) when all probes fail across targets, enabling direct use in scripts and health checks.

---

## Installation & Building

### Prerequisites
- **Linux / macOS**: `gcc` or `clang` with C17 support and `make`
- **Windows**: MinGW-w64 `gcc` (e.g., via Scoop/MSYS2/WinLibs)

### Linux / macOS
```bash
git clone https://github.com/FrizenSQD/netpulse-probe.git
cd netpulse-probe
make
./netpulse-probe --version
```

### Windows (PowerShell + MinGW-w64)
```powershell
git clone https://github.com/FrizenSQD/netpulse-probe.git
cd netpulse-probe
.\build.ps1 build
.\netpulse-probe.exe --version
```

### Build Optimized Stripped Binary
```bash
# Linux / macOS
make release

# Windows PowerShell
.\build.ps1 release
# Output: release-artifacts/netpulse-probe-v1.0.0-windows-x64.exe
```

---

## Usage

```text
netpulse-probe <host[:port]> [host2[:port] ...] [OPTIONS]
netpulse-probe --preset <global|dns|dev> [OPTIONS]
```

### Common Examples

```bash
# Quick multi-target TCP health check (10 probes each)
netpulse-probe 1.1.1.1:443 8.8.8.8:443 github.com:443 -c 10

# One-command VPN / ISP global health audit
netpulse-probe --preset global -c 8

# Measure plain HTTP HEAD TTFB on a custom endpoint
netpulse-probe http://example.com:80/ --http -c 5

# Export structured JSON report to a file for dashboards or CI artifacts
netpulse-probe --preset dev -c 5 --json --out dev-health.json

# Export CSV metrics with ASCII sparklines and no ANSI escape sequences
netpulse-probe 1.1.1.1:443 github.com:443 -c 6 --csv --ascii --no-color

# Probe an IPv6 service
netpulse-probe [::1]:8080 -c 5 -i 50 -t 1000
```

### Sample Terminal Output

```text
netpulse-probe v1.0.0 | mode: TCP connect | probes: 5 | timeout: 3000ms | preset: global

TARGET                   IP                   DNS      P50      P95      P99   JITTER    LOSS GRADE SPARKLINE
-----------------------------------------------------------------------------------------------------------------
1.1.1.1:443              1.1.1.1            0.1ms   14.2ms   16.8ms   17.1ms    1.2ms    0.0% A+    ▁▃▄█▂
8.8.8.8:443              8.8.8.8            0.1ms   18.4ms   22.0ms   22.5ms    1.9ms    0.0% A+    ▂▅█▃▁
9.9.9.9:443              9.9.9.9            0.1ms   24.7ms   31.2ms   32.1ms    3.1ms    0.0% A+    ▄▁█▅▂
github.com:443           140.82.121.4       4.8ms   41.5ms   49.2ms   50.4ms    4.0ms    0.0% A     ▃█▄▁▂
cloudflare.com:443       104.16.132.229     2.1ms   15.0ms   18.3ms   18.9ms    1.4ms    0.0% A+    ▂█▁▄▃

Summary: targets=5 | healthy(A+/A/B)=5/5 | avg_p50=22.76ms
```

### CLI Options

| Flag | Description | Default |
|---|---|---|
| `-c, --count <N>` | Number of probes per target (`1–1000`) | `5` |
| `-i, --interval <MS>` | Delay between consecutive probes in ms (`0–60000`) | `200` |
| `-t, --timeout <MS>` | Per-probe connect/HTTP timeout in ms (`50–60000`) | `3000` |
| `--http` | Send plain HTTP/1.1 `HEAD` request and measure TTFB (default port `80`) | `off` |
| `--path <PATH>` | HTTP request path for `--http` mode | `/` |
| `--preset <NAME>` | Built-in target set: `global`, `dns`, `dev` | none |
| `--json` | Output structured JSON report | table |
| `--csv` | Output RFC-4180 CSV report | table |
| `--ascii` | Render ASCII sparklines (`_.-:=+*#`) instead of UTF-8 blocks | UTF-8 |
| `--no-color` | Disable ANSI colors (also respects `NO_COLOR` env var and non-TTY) | auto |
| `-q, --quiet` | Omit header and summary footer in table output | `off` |
| `-o, --out <FILE>` | Write report to file instead of `stdout` | `stdout` |
| `-V, --version` | Print version and exit | — |
| `-h, --help` | Show help and exit | — |

---

## Architecture

```text
netpulse-probe/
├── include/
│   └── netpulse.h         # Public structs, constants, and module APIs
├── src/
│   ├── main.c             # Entrypoint, terminal UTF-8/ANSI setup, file output
│   ├── cli.c              # Flag parser, host[:port]/IPv6/URL parser, presets
│   ├── probe.c            # High-res timer, DNS timing, non-blocking TCP & HTTP HEAD
│   ├── stats.c            # Min/max/mean/stddev/jitter, R-7 percentiles, health grades
│   ├── sparkline.c        # UTF-8/ASCII sparkline renderer with ANSI latency coloring
│   └── format.c           # Table, RFC-8259 JSON, and RFC-4180 CSV serializers
├── tests/
│   └── test_netpulse.c    # Standalone unit & live loopback TCP/HTTP integration suite
├── Makefile               # Cross-platform GNU Make build/test/release targets
└── build.ps1              # Windows PowerShell build/test/release helper
```

### Health Grade Thresholds

| Grade | Criteria |
|---|---|
| `A+` | `0%` loss, `p95 <= 35ms`, `jitter <= 5ms` |
| `A` | `0%` loss, `p95 <= 100ms`, `jitter <= 25ms` |
| `B` | `loss <= 2%`, `p95 <= 200ms`, `jitter <= 50ms` |
| `C` | `loss <= 10%`, `p95 <= 400ms` |
| `D` | `loss < 25%` and reachable |
| `F` | `>= 25%` loss or `0` probes received |

---

## Running Tests

The standalone C test suite validates statistics math, percentile interpolation, sparkline rendering, target/CLI parsing, JSON/CSV escaping, and **live loopback TCP, closed-port, and HTTP HEAD probes**.

```bash
# Linux / macOS
make test

# Windows PowerShell
.\build.ps1 test
```

All code is compiled with strict warnings: `-std=c17 -O2 -Wall -Wextra -Werror`.

---

## License

MIT License — Copyright (c) 2026 Timur Tugarin. See [LICENSE](LICENSE) for details.
