# Linux terminal roadmap
Status is maintained in docs/engineering/STATUS.md; nothing here is assumed implemented.

| ID | Deliverable | Acceptance gate |
|---|---|---|
| M0 | Environment inventory, competitor/license research, ADRs, benchmark methodology, minimal CMake skeleton | Reproducible environment report; actual baseline data where tools/display available; initial commit only with permission; owner approves architecture |
| M1 | Wayland standalone terminal: PTY shell, parser/grid, CPU renderer, input/resize | Real interactive window; PTY lifecycle tests; headless tests + actual GUI check; baseline startup/PSS |
| M2 | Unicode/font fallback, clipboard, selection, scrollback, search, config, X11 | Protocol/Unicode conformance and negative tests; native Wayland and X11 tests; documented gaps |
| M3 | Profile-driven rendering/parser optimization | Matched-feature comparisons against foot/st/Ghostty/Alacritty and other available competitors; no regressions concealed |
| M4 | Tabs, pane trees, workspaces, optional session daemon | Detach/reattach, multi-pane, bounded replay, process cleanup; no daemon in standalone |
| M5 | External agent adapters: Claude Code, OpenCode, generic CLI; later Codex/Gemini | Real installed agents when authorized; mock fixtures for offline tests; reliable lifecycle, supported resume/events; no inference calls by scheduler |
| M6 | Worktrees, task DAG, bounded coordination, optional MCP server | Ownership tests, quotas, cancellation, conflict handling and access control; no blind merges |
| M7 | Ollama/llama.cpp integration, optional local profile | Hardware detection, model/license validation, explicit downloads, offline tests, no cloud fallback; external agent runtime handles reasoning |
| M8 | QR pairing, read-only remote monitoring, permissions, SSH/self-hosted environments, reference client | Expiry/replay/revocation/host identity tests; independent security review; phone UI deferred to native mobile project |
| M9 | Versioned plugin ABI, optional Lua; commercial license and sponsorship hooks; Core/Agent/Local packaging | Lazy loading, trusted vs isolated plugin distinction, license audit, signed offline verification; no ads in terminal output; legal approval before public distribution |
| M10 | Release candidate | Actual native checks, benchmarks, security review, reproducible packages, limitations and owner approval |

## Out of scope for Linux v1
Native macOS/Windows builds, full modal editor, full Android/iOS apps, cloud control plane, VM billing, custom agent reasoning, model training, custom inference engine. Keep protocol boundaries documented to accommodate those projects later. Internal window manager means app windows, tabs, splits and workspaces, not a Linux desktop compositor.
