# Engineering status
- Current milestone: M0 — deliverables drafted; **awaiting owner approval**
- Architecture approval: pending (ADRs 0001–0005 in `docs/adr/`, status Proposed)
- Base commit: none — repository has no commits. Worktree delegation disabled until an owner-authorized initial commit exists; all M0 work was done serially by the lead session.
- Current task: M0/approval-gate
- Active agents/worktrees: none
- Verified tests: toolchain smoke only — GCC 15.2 and Clang 21.1 compile C17 with `openpty`, ASan+UBSan and TSan builds run (scratch test, 2026-12-05); clang libFuzzer+ASan/UBSan runs. `tools/nt-validate.py`: 10 agents, 40 skills OK. No project code or tests exist yet.
- Verified benchmarks: PTY ceiling only — `docs/benchmarks/m0/pty-ceiling.json` (~166 MiB/s via `script`, 15 runs, governor powersave). No terminal or competitor measurements yet.
- Open blockers:
  1. **Wayland build deps missing** (no sudo by contract): owner must install dev packages, e.g. `libwayland-dev wayland-protocols libxkbcommon-dev libfreetype-dev libfontconfig-dev` (M2 later: `libharfbuzz-dev libxcb1-dev libxkbcommon-x11-dev`). Blocks M1.3 only.
  2. No initial commit → no worktrees. Needs owner authorization for a local commit.
  3. `perf_event_paranoid=4` blocks `perf` (owner sysctl if profiling wanted; not needed before M3).
- Known risks: C memory safety in parser/grid (mitigate: no-alloc parser, fuzzing, sanitizers); GNOME lacks server-side decorations (own minimal CSD required); HiDPI 2560×1600 repaint cost (damage tracking mandatory); terminal response echo-back injection (response allowlist); scrollback memory vs PSS goal (byte budget); few competitors installed (kitty, GNOME Terminal, Ptyxis only); licence entries in ADR-0005 unverified; repo root contains `native-terminal-claude-kit/` and `.zip` which should not be committed.
- Next: owner reviews ADRs and M1 slice; authorizes initial commit and dev-package install; then `/nt-next` starts M1.1.

## Proposed M1 slice (not started)
| Task | Scope | Owner | Blocked? |
|---|---|---|---|
| M1.1 core | CMake skeleton, `nt_core`: UTF-8 decoder, parser (ADR-0002 scope), grid (ADR-0003), unit + split-byte tests, fuzz target, throughput harness | nt-terminal | no (needs commit for worktree; else serial) |
| M1.2 pty | `nt_pty` spawn/lifecycle/bounded I/O, epoll loop, `nt --headless` dumping grid; PTY lifecycle tests | nt-terminal (after M1.1) | no |
| M1.3 window | xdg-shell, wl_shm, xkbcommon, FreeType/fontconfig glyph cache, damage render, resize, minimal CSD | nt-linux | **yes — dev packages** |
| M1.4 gate | real GNOME session check, startup/PSS baseline vs kitty/GNOME Terminal/Ptyxis, nt-qa sanitizer pass, nt-security review of parser/responses | lead + nt-qa/nt-security | after M1.3 |

## Work log
- 2026-12-05 M0 (lead, serial, no commit): environment inventory (`tools/nt-env.sh`, `docs/benchmarks/m0/environment.txt`); ADR-0001..0005 drafted; benchmark methodology + PTY ceiling baseline (`docs/benchmarks/METHODOLOGY.md`, `docs/benchmarks/m0/`). CMake skeleton deferred to M1.1 (a skeleton without sources would only be a placeholder). nt-architect/nt-performance delegation skipped: no committed base. Reviewer verdict: none yet — ADRs need owner review.
