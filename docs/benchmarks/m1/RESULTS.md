# M1 baseline results (2026-12-05)

Environment: `startup-env.txt` (Core Ultra 9 285H, governor **powersave**, GNOME Shell 50.1
Wayland, fractional scale 1.25, JetBrainsMono Nerd Font). Builds: nt Release clang 21.1.
Raw data: `startup-r2/` (run 1 in `startup/` had script bugs: gnome-terminal PSS lookup and
Ptyxis quoting — kept for transparency, not used). Reproduce: `tools/bench/startup.sh OUT 10`.

## Startup (10 sequential runs each, ms)
| Terminal | Metric | min | p50 | max |
|---|---|---|---|---|
| nt | launch → first frame committed (internal) | 41.6 | 49.4 | 67.4 |
| nt | launch → command executed in terminal | 25.2 | 31.5 | 34.4 |
| Ptyxis 50.1 | launch → command executed | 138.1 | 147.1 | 175.5 |
| GNOME Terminal 3.58 | launch → command executed | 579.2 | 606.2 | 649.6 |
| kitty 0.45.0 | launch → command executed | 565.9 | 612.3 | 672.9 |

Caveats: "command executed" is child-side and identical in method for all terminals, but nt
starts the shell *before* creating its window, so for nt it precedes the first frame; compare
nt's first-frame number against the others' command-executed numbers for a conservative view.
Competitors' first-frame time is not observable without compositor tracing (not done).
GNOME Terminal and Ptyxis use a resident server/agent; a warm server was already running for
Ptyxis (from the probe run). Matched features were NOT equal (kitty: GPU renderer, ligatures;
GNOME Terminal/Ptyxis: GTK, accessibility, tabs UI) — this is not a "fastest" claim.

Stretch target "warm startup < 10 ms": **not met** (49 ms to first frame). Known causes, to be
profiled in M3: fontconfig initialisation (~20 ms measured in font smoke test), font opened
twice (scale 1 for initial size, then 1.25 after the compositor's preferred scale), shm buffer
allocation at 1265×1538.

## Idle memory (PSS, kB, ~4 s after launch, `sleep 20` child excluded)
| Terminal | PSS | Processes counted |
|---|---|---|
| nt | 6 802 | nt (of which 3 800 kB is the window's shared-memory buffers; core anon+file ≈ 3 011 kB) |
| GNOME Terminal | 32 479 | gnome-terminal-server |
| kitty | 72 501 | kitty (GPU process memory not included) |
| Ptyxis | 83 655 | ptyxis + ptyxis-agent |

Stretch target "core idle PSS < 5 MiB": core met (≈2.9 MiB), total including window buffers
not met (6.6 MiB). M3 candidate: release the spare buffer when idle; buffer memory scales
with window size.
