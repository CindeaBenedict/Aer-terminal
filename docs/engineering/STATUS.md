# Engineering status
- Current milestone: M1 — GUI working on Wayland (M1.3 done); M1.4 gate partly done (baselines recorded; interactive owner check and independent review pending)
- Architecture approval: given via owner goal 2026-12-05 (ADRs 0001–0005; local commits authorized)
- Base commits: 3ca1835 (M0), 03d9fe8 (interface), HEAD on `main` (see `git log`)
- Active agents/worktrees: none (nt-terminal M1.1 finished, reviewed, merged at 9ce5523; its worktree `.claude/worktrees/agent-adf9ba02d5f0860fd` can be removed)

## Done and verified (2026-12-05)
| Area | What | Evidence |
|---|---|---|
| M1.1 core | `nt_core`: resumable VT parser (ADR-0002 scope), UTF-8 decoder, grid w/ row ring, alt screen, scroll regions, wide chars, byte-budgeted scrollback, response allowlist, OSC title sanitization, DEC special graphics (G0/G1, SO/SI) | `test_core` 770 checks; split-at-every-byte equivalence; `fuzz_term` 60 s / 1.33 M runs clean (worker run) |
| M1.2 pty/headless | `nt_pty` (posix_openpt, setsid, CLOEXEC, close_range of inherited fds, bounded write queue), epoll loop, `nt --headless` | `test_pty` 7 lifecycle tests (exit status, env/size, resize, 200 KiB write w/ EAGAIN, fd hygiene, SIGHUP on close, exec failure); `headless_echo` integration |
| Config | Schema-driven settings (X-macro), validation, reset, comment-preserving atomic save | `test_config`; `fuzz_config` 60 s / 4.87 M runs clean |
| Render | CPU primitives, row renderer (runs, inverse, dim, underline/strike, cursor styles, spans, opacity), procedural box drawing/blocks, dark/light tokens | `test_render` incl. WCAG contrast assertions |
| M1.3 GUI | Wayland window (xdg-shell, wl_shm, fractional scale, SSD/CSD, xkb compose/repeat, cursor-shape, clipboard), fontconfig/FreeType glyph cache w/ fallback + colour emoji, damage-driven rendering, scrollback view, selection/copy/paste, live config reload | screenshot `docs/screenshots/m1-default-dark.png` (frame dump, GNOME 50 @1.25); GUI run under ASan/UBSan clean; `test_input` key encoding |
| Layout | Pane tree: split, close, directional focus/swap, resize, zoom, balance, text serialization | `test_layout` |

Gate (`tools/nt-check.sh`, all 6 suites): gcc 15.2 debug ✔, clang 21.1 debug ✔, gcc ASan/UBSan ✔, clang ASan/UBSan ✔, release gcc/clang build ✔; zero warnings with project warning set.

## Benchmarks (governor powersave; raw files in docs/benchmarks/)
- Core parse throughput (Release, 120×40, 8 MiB scrollback, 64 MiB workload): gcc 188–199 MiB/s, clang 202–207 MiB/s — `m1/core-throughput.txt`
- End-to-end headless `nt --headless -- cat W`: 582 ± 65 ms (~110 MiB/s) vs raw PTY relay 394 ± 18 ms — `m1/headless-e2e.json`. Single-threaded parse is serialized after reads; candidate M3 work, not yet profiled (perf blocked, see below).
- Headless peak RSS 7.6 MiB (4 MiB scrollback budget filled). Binary 62 KiB, stripped 54 KiB, deps: libc only.
- GUI startup / idle PSS vs kitty, GNOME Terminal, Ptyxis: `docs/benchmarks/m1/RESULTS.md`. nt first frame p50 49.4 ms (target <10 ms NOT met); idle PSS 6.6 MiB total, ≈2.9 MiB core excl. window buffers. Competitors 32–84 MiB.
- Not measured yet: input latency, idle CPU/wakeups, matched-feature throughput in-window, foot/Alacritty/Ghostty/st (not installed).

## Open blockers
1. GUI deps installed by owner 2026-12-05 (resolved). Later (M2 X11/shaping): `libharfbuzz-dev libxcb1-dev libxkbcommon-x11-dev libxcb-shm0-dev`. Optional: `lua5.4 liblua5.4-dev` (plugins), `libqrencode-dev` (QR; or we implement QR encoding ourselves), `foot alacritty xterm vttest` (comparisons/conformance).
   No input-injection tool (ydotool/wtype) or compositor screenshot API usable on GNOME: interactive checks need the owner; visual checks use NT_SCREENSHOT frame dumps.
2. `kernel.perf_event_paranoid=4` blocks `perf`; owner may set `sudo sysctl kernel.perf_event_paranoid=1` for M3 profiling.
3. `~/.local/bin/ollama` is not a working binary (prints "Not: not found"; likely a failed download). Local-AI verification (M7) needs a working Ollama or llama.cpp install by the owner. Not touched.
4. Agent CLIs: only Claude Code 2.1.337 installed; OpenCode/Codex/Gemini CLI absent (adapters can be built, verified only against Claude Code + fixtures).

## Known gaps / risks
Combining marks dropped (no grapheme table yet, M2); no reflow on resize (M2); mouse modes, 2026 sync output, OSC 8/52/7/133 unsupported yet (M2); DECRQM answers 0 for unknown modes (spec-compliant); double-line box corners approximate; licence table in ADR-0005 unverified; nt_term_new at max 4096² allocates 2×256 MiB (bounded but large).

## Next actions
1. M1.4 gate: owner interactive check (typing, vim/htop, resize, selection+copy/paste, scroll, close button); independent nt-qa + nt-security review of PTY/parser/clipboard paths; then M2 (X11, keybindings config, mouse reporting, OSC 8/52/133, search, reflow, combining marks) and M3 startup/memory work (fontconfig cost, double font open, idle buffer release).
2. Unblocked meanwhile: M2 core items (combining marks, reflow, mouse modes, OSC 8/52/133, search API), M5 agent adapter core (process/worktree management, verified with Claude Code), M9 plugin C ABI (dlopen).

## Work log
- 2026-12-05 M0 (lead): environment inventory, ADR-0001..0005, PTY ceiling baseline. Commit 3ca1835.
- 2026-12-05 M1 (lead + nt-terminal worktree): interface 03d9fe8; pty/headless 386ed76; config 2191b96; render b3c191d; layout c61c442; core merged 9ce5523 after lead review (parser state machine reviewed line-by-line); integration fixes (inherited-fd leak found by CTest, dash printf escapes); DEC graphics charset. Reviewer verdict: lead review only; independent nt-qa/nt-security review pending for M1 gate.
- 2026-12-05 M1.3 (lead): GUI 49a74d2; owner installed Wayland/font dev packages; bugs found+fixed during bring-up: configure-before-assign crash, oversized colour emoji, monochrome emoji preference, Wayland global leaks (ASan). Baselines in docs/benchmarks/m1/RESULTS.md.
