---
name: nt-benchmark
description: Measure terminal performance reproducibly and compare equivalent workloads.
---
Define workload, baseline commit, comparator versions and features. Record OS, CPU, governor, GPU, compositor, font, flags, terminal dimensions, scrollback and shell. Separate cold/warm startup, first frame, shell readiness, parser throughput, rendering and full output. Collect repeated raw samples and p50/p95/p99 where meaningful. Use smaps_rollup for PSS/RSS when available; distinguish child/daemon/model memory. Avoid concurrent tests; note thermal/cache noise. Store raw data and exact commands under docs/benchmarks or an ignored output directory with durable summary. Compare correctness before performance; no unsupported claims.
