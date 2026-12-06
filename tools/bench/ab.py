#!/usr/bin/env python3
"""Interleaved A/B throughput comparison of two bench_core binaries over a workload set.
Usage: python3 -I tools/bench/ab.py BASE_BIN CAND_BIN OUT.json WORKLOAD... [--runs N] [--seed S] [--cpu C]

--cpu C pins both binaries to CPU C (taskset). On hybrid CPUs (this machine: P-cores 0-5, E-cores
6-13, LP-E 14-15) unpinned runs mix core types and produce bimodal samples (~2x apart for ascii).

Per workload: N rounds; each round runs BASE and CAND once in random order (controls drift,
thermal and frequency effects). Metric: MiB/s reported by bench_core. Reports median, mean,
stdev, p95 of each, the median ratio CAND/BASE with a 95% bootstrap CI (10 000 resamples of
paired rounds), and a Holm-corrected decision across workloads at alpha = 0.05 using the
paired sign test. An improvement is 'accepted' only if the CI lower bound > 1 + MIN_EFFECT.
Raw samples are written to OUT.json."""
import json
import math
import os
import random
import statistics as st
import subprocess
import sys

MIN_EFFECT = 0.05  # predefined minimum meaningful improvement (5 %)

args = [a for a in sys.argv[1:]]
runs, seed, cpu = 21, 1, None
if "--runs" in args:
    i = args.index("--runs"); runs = int(args[i + 1]); del args[i:i + 2]
if "--seed" in args:
    i = args.index("--seed"); seed = int(args[i + 1]); del args[i:i + 2]
if "--cpu" in args:
    i = args.index("--cpu"); cpu = args[i + 1]; del args[i:i + 2]
base, cand, out, workloads = args[0], args[1], args[2], args[3:]
rng = random.Random(seed)


def run(binary, w):
    o = subprocess.run((["taskset", "-c", cpu] if cpu else []) + [binary, w], check=True, capture_output=True, text=True).stdout
    return float(o.split("MiB/s=")[1].split()[0])


def pct(xs, p):
    s = sorted(xs)
    k = (len(s) - 1) * p
    f = math.floor(k)
    return s[f] + (s[min(f + 1, len(s) - 1)] - s[f]) * (k - f)


def sign_test_p(diffs):
    n = sum(1 for d in diffs if d != 0)
    k = sum(1 for d in diffs if d > 0)
    tail = sum(math.comb(n, i) for i in range(max(k, n - k), n + 1)) / 2 ** n
    return min(1.0, 2 * tail) if n else 1.0


report = {"base": base, "cand": cand, "runs": runs, "seed": seed, "cpu": cpu, "min_effect": MIN_EFFECT, "workloads": {}}
for w in workloads:
    a, b = [], []
    run(base, w); run(cand, w)  # warm page cache, not recorded
    for _ in range(runs):
        order = [(base, a), (cand, b)]
        rng.shuffle(order)
        for binary, sink in order:
            sink.append(run(binary, w))
    ratios = [y / x for x, y in zip(a, b)]
    boots = []
    for _ in range(10000):
        idx = [rng.randrange(runs) for _ in range(runs)]
        boots.append(st.median([b[i] for i in idx]) / st.median([a[i] for i in idx]))
    boots.sort()
    lo, hi = boots[249], boots[9749]
    report["workloads"][os.path.basename(w)] = {
        "base": a, "cand": b,
        "base_median": st.median(a), "cand_median": st.median(b),
        "base_mean": st.mean(a), "cand_mean": st.mean(b),
        "base_stdev": st.stdev(a), "cand_stdev": st.stdev(b),
        "base_p95": pct(a, 0.95), "cand_p95": pct(b, 0.95),
        "ratio_median": st.median(b) / st.median(a), "ratio_ci95": [lo, hi],
        "paired_ratio_median": st.median(ratios),
        "sign_test_p": sign_test_p([y - x for x, y in zip(a, b)]),
    }

# Holm-Bonferroni over workloads.
items = sorted(report["workloads"].items(), key=lambda kv: kv[1]["sign_test_p"])
m = len(items)
still = True
for rank, (name, r) in enumerate(items):
    thr = 0.05 / (m - rank)
    still = still and r["sign_test_p"] <= thr
    r["holm_significant"] = still
    if r["holm_significant"] and r["ratio_ci95"][0] > 1 + MIN_EFFECT:
        r["verdict"] = "improvement"
    elif r["holm_significant"] and r["ratio_ci95"][1] < 1:
        r["verdict"] = "REGRESSION"
    else:
        r["verdict"] = "no meaningful change"

with open(out, "w") as f:
    json.dump(report, f, indent=1)
print(f"{'workload':10} {'base MiB/s':>11} {'cand MiB/s':>11} {'ratio':>6} {'95% CI':>15} {'p(sign)':>8}  verdict")
for name, r in report["workloads"].items():
    print(f"{name:10} {r['base_median']:11.1f} {r['cand_median']:11.1f} {r['ratio_median']:6.3f} "
          f"[{r['ratio_ci95'][0]:.3f},{r['ratio_ci95'][1]:.3f}] {r['sign_test_p']:8.2g}  {r['verdict']}")
