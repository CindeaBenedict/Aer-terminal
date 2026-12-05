#!/usr/bin/env python3
"""Deterministic VT workload: ASCII lines, SGR colour changes, UTF-8 (incl. wide CJK), cursor moves.
Usage: gen_workload.py OUT_PATH [MIB]"""
import random, sys
out, mib = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 64
rng = random.Random(20261205)
words = ["alpha", "beta", "gamma", "délta", "ε", "日本語", "表示", "λx", "foo_bar", "0x7fff", "→", "✓"]
target = mib * 1024 * 1024
with open(out, "wb") as f:
    n = 0
    while n < target:
        parts = []
        for _ in range(rng.randint(4, 14)):
            if rng.random() < 0.25:
                parts.append(f"\x1b[{rng.randint(30, 37)};{rng.randint(40, 47)}m")
            parts.append(rng.choice(words))
        line = " ".join(parts) + "\x1b[0m"
        if rng.random() < 0.05:
            line += f"\x1b[{rng.randint(1, 40)};{rng.randint(1, 120)}H"
        b = (line + "\r\n").encode()
        f.write(b); n += len(b)
