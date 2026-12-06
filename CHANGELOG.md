# Changelog

All notable changes to `netpulse-probe` are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-06

### Added
- **Zero-dependency C17 core** compiling cleanly with `-Wall -Wextra -Werror` on Windows (Winsock2 + `QueryPerformanceCounter`) and Linux/macOS (POSIX sockets + `clock_gettime`).
- **Multi-stage network probing (`src/probe.c`)**:
  - DNS resolution timing via `getaddrinfo()` with IPv4/IPv6 multi-address fallback.
  - Non-blocking TCP `connect()` RTT timing with strict per-probe timeout enforcement.
  - Optional plain HTTP/1.1 `HEAD` mode (`--http`, `--path`) measuring HTTP TTFB and status codes.
- **Statistical telemetry & grading (`src/stats.c`)**:
  - Min, max, mean, population standard deviation, RFC-3550-inspired consecutive delta jitter, loss percentage, and interpolated percentiles (`p50`, `p95`, `p99`).
  - Composite health grades (`A+`, `A`, `B`, `C`, `D`, `F`) derived from packet/probe loss, tail latency (`p95`), and jitter.
- **Terminal sparklines (`src/sparkline.c`)**:
  - UTF-8 block sparklines (`▁▂▃▄▅▆▇█` with `×` loss markers), `--ascii` fallback (`_.-:=+*#` / `x`), and ANSI latency color coding with `NO_COLOR` / non-TTY auto-detection.
- **Structured exporters (`src/format.c`)**:
  - Aligned terminal table with diagnostic error summaries.
  - Escaped RFC-8259 JSON (`--json`) and RFC-4180 CSV (`--csv`) output to `stdout` or file (`--out`).
- **Built-in diagnostic presets (`src/cli.c`)**:
  - `--preset global`, `--preset dns`, and `--preset dev` for one-command VPN/ISP/developer registry checks.
- **Automated test suite (`tests/test_netpulse.c`)**:
  - 22 unit and live loopback TCP/HTTP/closed-port integration tests (179 assertions) plus GitHub Actions CI for Linux and Windows.
