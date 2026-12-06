# Security review — M1 untrusted-input paths (M1.4 gate)

- Date: 2026-12-06. Base: ca5658d. Reviewer: nt-security (read-only, independent of the code's
  author). The reviewer read code only and ran nothing. Lead verified the findings, fixed them and
  ran the checks. QA negative tests: see STATUS (nt-qa, separate report).
- Scope: `src/pty/pty.c`; `src/core/parser.c dispatch.c grid.c term.c`; clipboard, paste and key input
  (`src/wl/wayland.c`, `src/app/gui.c`, `src/app/input.c`); `nt --headless`. Items in REVIEW-M3.md
  are not repeated here.
- Re-review of fixes 30f26cb (nt-security, read-only): accept with changes; changes applied.
- Verdict: no Critical or High findings. PTY, parser, dispatch and grid were found sound by reading:
  memory safety, parameter clamps, the response allowlist and title sanitization.

| ID | Sev | Finding | Status |
|---|---|---|---|
| F1 | Medium | `src_send` (wayland.c) wrote to the receiver's fd, which may be blocking, after `poll(POLLOUT)`, and had no overall deadline. A reader that stops reading (`wl-paste \| sleep 1000` with more than 64 KiB on the clipboard) froze the GUI thread. | Fixed: the fd is set to O_NONBLOCK and the whole send gets a 500 ms budget. A stalled reader receives a truncated paste. Not tested automatically: it needs a second Wayland client and an owner-initiated copy (owner check). Re-review residual: the bound is 500 ms *per receive request*; a client issuing repeated receives on unread pipes can stall the UI repeatedly. Open, M2: asynchronous send via the event loop. |
| F2 | Low | The title was truncated to 255 bytes without regard to UTF-8 boundaries, so invalid UTF-8 could reach `xdg_toplevel.set_title`. | Fixed: a split sequence at the end is dropped. The ASan GUI run with a 270-byte title of € signs was clean. |
| F3 | Low | `dd_offer` adopted every new offer, including drag-and-drop offers, as the clipboard offer, and destroyed the real one. | Fixed: a new offer is held as pending until `selection` adopts it or `enter` (drag and drop, not supported) destroys it. Mime flags are tracked per pending offer. Interactive check: owner. |
| F4 | Low | Headless: when backpressured, the level-triggered stdin kept firing, so `yes \| nt --headless -- sleep 30` spun at 100 % CPU. | Fixed: stdin is removed from epoll while the PTY queue is more than half full, and re-added once it drains. Verified: `yes \| nt --headless -- sleep 3` used 0.00 s user and 0.00 s sys. |
| F5 | Low | Headless on SIGINT/SIGTERM: `waitpid(-1)` had no bound, so a child that ignores SIGHUP hung nt. The run also returned 0. | Fixed: the child is reaped by pid within 1 s, then its process group is killed with SIGKILL. An interrupted run returns 128+signo. Verified: a child with `trap "" HUP`, sent SIGTERM, finished in 1.04 s with rc 143 and left no child behind. |
| F6 | Low | If `nt_pty_resize` failed after the grid had resized, the GUI kept the old column count, which could cause an out-of-bounds read on shrink. No trigger was found. | Fixed: `nt_session_resize` fails only if the grid did not resize. An ioctl failure is logged. |
| F7 | Low | Paste kept C1 controls (raw 0x80–0x9F and U+0080–U+009F) and malformed UTF-8. An 8-bit-aware program might read `\x9b201~` as the end of a bracketed paste. | Fixed: the paste is validated as strict UTF-8. Malformed bytes and U+0080–U+009F are dropped, so the output never grows. Verified with 13 cases (C1 raw and encoded, overlong, surrogate, above U+10FFFF, truncated, NBSP kept) under ASan/UBSan; they move to `tests/app/test_input.c`. |
| F8 | Low | A paste source that never closes its pipe blocked every later paste. | Partly fixed: a new selection aborts the pending paste. No timer: a single stalled source still blocks pasting until the selection changes. |
| F9 | Info | The child calls `setenv`, `unsetenv` and `execvp` after `fork`, which are not async-signal-safe. This is safe today because the spawn happens before any thread exists. | Open, M2 (panes spawn while threads run): build envp and resolve the path before fork, then use `execve`. |
| F10 | Info | The fallback when `close_range` is unavailable closes only fds 3–1023 (kernels older than 5.9). | Open, M2. |
| F11 | Info | A paste larger than the free space in the 256 KiB write queue is dropped whole and only reported on stderr. | Open, M2: document it or stream large pastes. |
| R1 | Info | Re-review: a `selection` offer not announced by `data_offer` would leak; `len + 12` could wrap for huge `len`; headless left O_NONBLOCK on stdin (pre-existing). | Fixed (destroy offer, overflow guard, restore stdin flags). |
| R2 | Info | Headless interrupt kills only the child's process group; jobs moved to other groups that ignore SIGHUP survive. | Accepted, documented. |
| F12 | Info | Terminal replies (DA, DSR, CPR, DECRQM) are queued as child input. Their grammar is fixed: digits and `;?$yRc[`. | Accepted (same as xterm). |

Untested surfaces: the `close_range` fallback on old kernels, and DnD and clipboard behaviour with real
clients. The second is part of the owner's interactive M1.4 check.
