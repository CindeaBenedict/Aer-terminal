#!/usr/bin/env python3
"""Interleaved startup A/B for aer builds: launch -> first committed frame (wall clock).
Usage: python3 -I tools/bench/startup_ab.py BASE_NT CAND_NT OUT.json [--runs N]

Each round launches BASE and CAND once in random order with AER_TRACE_STARTUP=1 and
`-e sh -c 'sleep 0.4'`; t0 is taken immediately before fork/exec, t1 is the
`first-frame-realtime-ns` line the build prints after its first wl_surface.commit.
Reports median/mean/stdev/p95/p99 and the median ratio with a 95 % bootstrap CI.
Requires a Wayland session. Machine state is recorded separately (tools/aer-env.sh)."""
import json
import math
import random
import statistics as st
import subprocess
import sys
import time

args = sys.argv[1:]
runs = 30
if "--runs" in args:
    i = args.index("--runs"); runs = int(args[i + 1]); del args[i:i + 2]
base, cand, out = args
rng = random.Random(7)
env = dict(__import__("os").environ, AER_TRACE_STARTUP="1")


def once(binary):
    t0 = time.time_ns()
    p = subprocess.Popen([binary, "-e", "sh", "-c", "sleep 0.4"], stderr=subprocess.PIPE, text=True, env=env)
    _, err = p.communicate(timeout=10)
    for line in err.splitlines():
        if "first-frame-realtime-ns" in line:
            return (int(line.split()[-1]) - t0) / 1e6
    raise RuntimeError(f"{binary}: no first-frame line: {err!r}")


def pct(xs, p):
    s = sorted(xs)
    k = (len(s) - 1) * p
    f = math.floor(k)
    return s[f] + (s[min(f + 1, len(s) - 1)] - s[f]) * (k - f)


a, b = [], []
once(base); once(cand)  # warm caches (this is a warm-start measurement)
for _ in range(runs):
    order = [(base, a), (cand, b)]
    rng.shuffle(order)
    for binary, sink in order:
        sink.append(once(binary))
        time.sleep(0.2)
boots = []
for _ in range(10000):
    idx = [rng.randrange(runs) for _ in range(runs)]
    boots.append(st.median([b[i] for i in idx]) / st.median([a[i] for i in idx]))
boots.sort()
summ = lambda xs: {"median": st.median(xs), "mean": st.mean(xs), "stdev": st.stdev(xs),
                   "min": min(xs), "p95": pct(xs, .95), "p99": pct(xs, .99), "max": max(xs)}
rep = {"base": base, "cand": cand, "runs": runs, "base_ms": a, "cand_ms": b,
       "base_summary": summ(a), "cand_summary": summ(b),
       "ratio_median": st.median(b) / st.median(a), "ratio_ci95": [boots[249], boots[9749]]}
json.dump(rep, open(out, "w"), indent=1)
for k in ("base", "cand"):
    s = rep[k + "_summary"]
    print(f"{k}: median {s['median']:.1f} ms  mean {s['mean']:.1f} ± {s['stdev']:.1f}  min {s['min']:.1f}  "
          f"p95 {s['p95']:.1f}  p99 {s['p99']:.1f}")
print(f"ratio cand/base {rep['ratio_median']:.3f}  95% CI [{rep['ratio_ci95'][0]:.3f}, {rep['ratio_ci95'][1]:.3f}]")
