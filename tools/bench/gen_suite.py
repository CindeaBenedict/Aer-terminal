#!/usr/bin/env python3
"""Primary core-throughput workload suite (fixed before optimisation; see docs/performance/SUITE.md).
Usage: python3 -I tools/bench/gen_suite.py OUT_DIR [MIB]
Writes deterministic files; contents depend only on this script and the seed. Suite v1.
Lines end in CRLF, as a PTY with ONLCR delivers them.

  ascii    plain printable ASCII lines of varying length (cat of source/logs)
  sgr      dense 256-colour and truecolour SGR changes between short words
  unicode  Latin-1/Greek/Cyrillic, CJK (wide), emoji, combining marks
  scroll   scroll region + cursor addressing + erase (full-screen TUI redraw)
  mixed    the M0 workload mix (ASCII, SGR, UTF-8, cursor moves)
  holdout  validation only, never used for tuning: log-like lines w/ timestamps, tabs, colours
"""
import os
import random
import sys

out_dir = sys.argv[1]
mib = int(sys.argv[2]) if len(sys.argv) > 2 else 32
target = mib * 1024 * 1024
os.makedirs(out_dir, exist_ok=True)

ASCII_WORDS = [w.strip() for w in """int return static const struct void if else for while size_t uint8_t
    the of and to in is that it with as was on for are be this have from by error warning info debug
    0x7fff 1024 {} () [] -> == != <= >= && || /* */ // # include define""".split()]


def write(name, gen):
    rng = random.Random(20261205 + sum(map(ord, name)))  # deterministic per workload
    n = 0
    with open(os.path.join(out_dir, name), "wb") as f:
        while n < target:
            b = gen(rng)
            f.write(b)
            n += len(b)


def ascii_line(rng):
    k = rng.randint(0, 18)
    return (" " * rng.choice((0, 4, 8)) + " ".join(rng.choice(ASCII_WORDS) for _ in range(k)) + "\r\n").encode()


def sgr_line(rng):
    parts = []
    for _ in range(rng.randint(4, 16)):
        r = rng.random()
        if r < 0.4:
            parts.append(f"\x1b[38;5;{rng.randint(0, 255)}m")
        elif r < 0.7:
            parts.append(f"\x1b[38;2;{rng.randint(0, 255)};{rng.randint(0, 255)};{rng.randint(0, 255)}m")
        elif r < 0.8:
            parts.append(f"\x1b[1;4;48;5;{rng.randint(0, 255)}m")
        parts.append(rng.choice(ASCII_WORDS))
    return (" ".join(parts) + "\x1b[0m\r\n").encode()


UNI = ["café", "naïve", "Ωμέγα", "привет", "日本語", "表示する", "한국어", "中文字符", "🙂", "🚀", "✓", "→",
       "é", "ä", "ﬁ", "Ⅻ", "½", "ß", "ŝ", "ğ"]


def unicode_line(rng):
    return (" ".join(rng.choice(UNI + ASCII_WORDS[:10]) for _ in range(rng.randint(3, 14))) + "\r\n").encode()


def scroll_block(rng):
    # One 'frame' of a TUI: set region, write lines at addressed positions, scroll, erase.
    s = [f"\x1b[{rng.randint(1, 5)};{rng.randint(30, 40)}r"]
    for _ in range(rng.randint(5, 20)):
        s.append(f"\x1b[{rng.randint(1, 40)};{rng.randint(1, 100)}H")
        s.append(rng.choice(("\x1b[K", "\x1b[1K", "", "")))
        s.append(" ".join(rng.choice(ASCII_WORDS) for _ in range(rng.randint(1, 6))))
    s.append("\x1b[%dS" % rng.randint(1, 3) if rng.random() < 0.5 else "\x1b[%dT" % rng.randint(1, 3))
    s.append("\x1b[r\x1b[40;1H\n")
    return "".join(s).encode()


MIXED = ["alpha", "beta", "gamma", "délta", "ε", "日本語", "表示", "λx", "foo_bar", "0x7fff", "→", "✓"]


def mixed_line(rng):
    parts = []
    for _ in range(rng.randint(4, 14)):
        if rng.random() < 0.25:
            parts.append(f"\x1b[{rng.randint(30, 37)};{rng.randint(40, 47)}m")
        parts.append(rng.choice(MIXED))
    line = " ".join(parts) + "\x1b[0m"
    if rng.random() < 0.05:
        line += f"\x1b[{rng.randint(1, 40)};{rng.randint(1, 120)}H"
    return (line + "\r\n").encode()


LEVELS = ["\x1b[32mINFO\x1b[0m", "\x1b[33mWARN\x1b[0m", "\x1b[31mERROR\x1b[0m", "DEBUG"]


def holdout_line(rng):
    ts = f"2026-12-{rng.randint(1, 28):02d}T{rng.randint(0, 23):02d}:{rng.randint(0, 59):02d}:{rng.randint(0, 59):02d}"
    msg = " ".join(rng.choice(ASCII_WORDS + UNI[:4]) for _ in range(rng.randint(2, 20)))
    return f"{ts}\t{rng.choice(LEVELS)}\t[{rng.randint(1000, 9999)}]\t{msg}\r\n".encode()


write("ascii", ascii_line)
write("sgr", sgr_line)
write("unicode", unicode_line)
write("scroll", scroll_block)
write("mixed", mixed_line)
write("holdout", holdout_line)
