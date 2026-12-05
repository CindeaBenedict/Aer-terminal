# ADR-0001: PTY, process and event-loop model
Status: Proposed (M0) — awaiting owner approval

## Context
M1 needs one shell in one window with low input latency, no idle wakeups and clean lifecycle. M4 adds tabs/panes and an optional detachable daemon, so the terminal engine must not depend on the window or on owning the PTY directly.

## Decision
- **Single-threaded `epoll` loop** for M1: PTY master fd, Wayland display fd, `signalfd` (SIGCHLD, SIGTERM, SIGINT), and a `timerfd` armed only while something needs it (key repeat, cursor blink if enabled). No timer runs while idle.
- **PTY setup**: `posix_openpt(O_RDWR|O_NOCTTY|O_CLOEXEC)`, `grantpt`, `unlockpt`, `ptsname_r`; child does `setsid`, opens the slave, `TIOCSCTTY`, dup2 to 0/1/2, resets signal mask and dispositions, sets `TERM`/`COLORTERM`, execs the user shell (`$SHELL`, then `getpwuid` fallback, then `/bin/sh`). All parent fds are `O_CLOEXEC`. Master is non-blocking.
- **Bounded I/O**: read up to 64 KiB per wakeup and cap parse work per loop iteration so keyboard input and frame callbacks are serviced during floods. Writes to the PTY go through a bounded non-blocking queue (`EPOLLOUT` only while the queue is non-empty); on overflow, input is dropped with a visible indicator rather than unbounded growth.
- **Lifecycle**: SIGCHLD → `waitpid(WNOHANG)` loop; on child exit, drain the master until `EIO`/EOF, then close the window (configurable "hold" in M2). On window close: SIGHUP to the session's process group, short grace period, no SIGKILL by default in M1.
- **Resize**: `TIOCSWINSZ` after grid resize; the kernel delivers SIGWINCH to the foreground group.
- **Layering**: `nt_term` (parser + grid + response queue, pure, no I/O) ← `nt_pty` (spawn/read/write) ← `nt_app` (loop + window). The M4 daemon can host `nt_term` + `nt_pty` without a window.

## Alternatives
Render thread / IO thread: rejected for M1; adds synchronization before a measured need. Revisit in M3 only with profiling evidence. `forkpty` (libutil): acceptable but hides error steps; use explicit calls.

## Consequences
Simple and deterministic; a slow render blocks reads (bounded by per-iteration caps). Needs tests: child exit, partial writes, EAGAIN, EIO on hangup, signal delivery, fd leakage into child (`/proc/self/fd` check).
