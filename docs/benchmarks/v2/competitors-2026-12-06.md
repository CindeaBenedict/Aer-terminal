# Competitors, 2026-12-06 (aer 59d2a29, gcc release)

## Builds (scratch folder, no system packages installed)
| Terminal | Source / version | Licence | Build | Stripped size |
|---|---|---|---|---|
| aer | 59d2a29 | (project) | gcc 15 Release | 240 440 B |
| zt | github.com/midasdf/zt v0.11.0 (85f5b526a34a) | MIT | Zig 0.17.0 (sha256 1cbe9df9…2026), `-Dbackend=wayland -Doptimize=ReleaseFast` | 4 640 864 B (embeds fonts) |
| TildaZ | github.com/ensky0/tildaz d7227011aa6f (2026-12-06) | **AGPL-3.0-or-later**: study only, nothing copied | Zig 0.17.0, `-Doptimize=ReleaseFast` | 3 575 432 B |
| kitty | distro 0.45.0 | GPL-3.0 | packaged | — |

- **TildaZ was built but not run.** On its first launch it installs GNOME Shell extensions, autostart entries and a desktop file into the user session. That needs owner approval, or a throwaway session.
- **"cotty" is unresolved.** The GitHub projects of that name (openbasalt/cotty, tylerbroqs/cotty, winebarrel/cotty) are shared-session or agent PTY tools in Go, not standalone GUI terminal emulators. The owner needs to name the intended project.

## Command startup and idle memory
Command: `tools/bench/competitors.py`, 15 interleaved rounds, CPUs 0-5. Raw data: `competitors-startup-pss.json`.
- **cmd** = launch (just before execve) → command running inside the terminal.
- **PSS** = after 3 s idle, terminal processes only.

| | cmd median | cmd min | idle PSS | PSS excl. window buffers |
|---|---|---|---|---|
| aer | **2.90 ms** | 2.81 | **4 438 kB** | 2 550 kB |
| zt | 33.4 ms | 27.4 | 8 639 kB | 5 057 kB |
| kitty | 748 ms | 673 | 69 505 kB | 69 049 kB (GPU) |

## In-window drain (`cat` 17 MB inside the terminal)
Command: `tools/bench/drain.py --runs 7 --terms aer,zt,kitty` under `taskset -c 0-5`. Raw data: `competitors-drain.json`. Values are median ms; lower is better.

| | ascii | unicode | sgr | scroll | mixed |
|---|---|---|---|---|---|
| aer | 251.1 | 241.3 | **187.6** | **210.0** | **221.0** |
| zt | **210.9** | **226.6** | 327.3 | 281.4 | 251.6 |
| kitty | 421.5 | 470.0 | 391.8 | 383.0 | 425.9 |

**Losses: zt beats aer on ascii (aer takes 1.19× as long) and unicode (1.06×).**

Settings are not matched:
- zt runs at 80×24 with a built-in 8×16 bitmap font, 10 000 lines and a 120 fps cap. Its geometry is compile-time and aer has no geometry option yet.
- aer runs at 100×30 with an 11 pt fontconfig monospace font and an 8 MiB history.
- kitty runs at 100×30, 11 pt, 10 000 lines.

## aer drain breakdown (ascii)
- `AER_TRACE_STARTUP` stats: pump (reads + parse) 167–200 ms; render 10–11 ms over 6–8 frames; drain 229–254 ms.
- strace: 2 889 reads, averaging about 5.9 KiB each.
- Next hypotheses:
  - overlap PTY reads with parsing, for example a reader thread or a larger kernel buffer. Measure the zt-style single-thread first.
  - ASCII fast-path cost per 4–6 KiB feed call.
