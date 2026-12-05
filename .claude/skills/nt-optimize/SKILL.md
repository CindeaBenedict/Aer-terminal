---
name: nt-optimize
description: Profile before optimizing a C hot path; retain only verified improvements.
---
Reproduce baseline with representative workload, then use perf stat/record, heaptrack, strace or compiler output as appropriate. Pick one bottleneck and test one change. Consider layout, allocation, syscall batching and incremental work before SIMD or assembly. Run correctness tests and matched benchmarks; document trade-offs and rollback regressions. Use portable fallback and runtime feature selection if adding CPU-specific code.
