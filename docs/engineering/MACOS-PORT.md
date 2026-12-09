# macOS port: cost model, proofs and design

Goal (owner, 2026-12-08): port aer to macOS with the Linux mentality (as light and as fast as
possible). Method: model every cost, prove which design minimises it, build the rough port, then
measure and optimise each macOS-specific part until it matches Linux.

Status of evidence: the Linux numbers below are measured (see STATUS.md, `docs/benchmarks/`). Every
macOS number is a **model input to be measured on hardware**; none is claimed. No Mac, SDK or
Mach-O linker is available on the development machine, so macOS code is written against the
documented APIs and cannot be compiled or run here (blocker B-MAC in STATUS).

## 0. Notation

| Symbol | Meaning |
|---|---|
| `W, H` | window size in device pixels (`W = s·w`, `s` = backing scale, 2 on Retina) |
| `c_w, c_h` | cell size in device pixels |
| `R, C` | rows and columns, `R = ⌊H/c_h⌋`, `C = ⌊W/c_w⌋` |
| `d` | damaged rows in a frame (`0 ≤ d ≤ R`) |
| `f` | display refresh rate (60 Hz, 120 Hz ProMotion) |
| `M = 4·W·H` | bytes of one ARGB8888 frame buffer |
| `ρ` | render cost per device pixel of a warm row (Linux measured) |

Measured anchors (Linux, this machine): warm full frame 0.27–0.30 ms for ~1265×764 px, so
`ρ ≈ 0.29 ms / 0.97 Mpx ≈ 0.30 ns/px` on a P-core; in-process parse ≈ 270 MiB/s; first frame
9–24 ms (compositor-dependent); idle PSS 4.5–5.1 MiB, of which the shm buffer is ~1.9 MiB.

The shared C17 core (parser, grid, scrollback, reflow, search, layout, config, renderer) is
platform-independent and is reused unchanged; its costs are identical on both platforms for the
same CPU. Everything below concerns the platform layer only.

## 1. Presentation: how pixels reach the screen

Per-frame cost of a CPU renderer = render work + transfer work.

**Render work** with damage tracking is `ρ·W·c_h·d`. The renderer already redraws only damaged
rows given the buffer's previous contents (`aer_win_begin` returns `last_frame`).

**Transfer work** depends on the presentation API:

| Option | Bytes moved per frame | Buffers | Notes |
|---|---|---|---|
| A. `drawRect:` + `CGBitmapContextCreateImage` / `layer.contents = CGImage` | `M` (whole image copied/uploaded each frame) | 1 + CA copy | simplest |
| B. `CALayer.contents = IOSurface`, CPU writes surface | `0` copy; WindowServer samples the surface directly | ≥ 2 | zero-copy |
| C. Metal texture upload of damage | `4·W·c_h·d` | 2–3 + GPU | GPU dependency |

**Proposition 1 (transfer).** For a single-row update (typing, `d = 1`) on a 13" Retina window
of `W×H = 2560×1600`, option A moves `M = 16.4 MB`; option B moves 0 bytes and renders
`4·W·c_h ≈ 0.36 MB` (`c_h ≈ 36`). The ratio is `H/c_h ≈ 44`. At `f = 120 Hz` under a full-rate
flood, A sustains `M·f ≈ 1.97 GB/s` of copying in addition to rendering; B sustains none.
∴ B dominates A on both bandwidth and power for every `d < R`, and equals it in render work at
`d = R`. C adds a GPU context (tens of MB of driver memory, a GPU power domain wake per frame)
for no reduction below B's zero copy. **Choose B.**

**Lemma 2 (buffer count lower bound).** With zero-copy presentation the compositor reads the
displayed buffer asynchronously. Writing it while displayed can tear. Hence at least one buffer
is displayed and one is written: `n ≥ 2`. With `n = 2` the writer only blocks if the compositor
still holds the back buffer; IOSurface's `IOSurfaceIsInUse` reports this, and a third buffer is
needed only when that occurs. Linux allows up to 3 lazily; the macOS layer uses the same lazy
policy (`NBUF = 3`, allocated only on demand), so steady state is 2.

**Proposition 3 (buffer-age repair is exact).** Let buffer `b` last show frame `F_b` and the frame
to draw be `N`. Pixels of `b` differ from frame `N` only inside `U = ⋃_{k=F_b+1}^{N} D_k`, where
`D_k` is frame `k`'s damage. Redrawing exactly `U` therefore yields frame `N` (induction on `k`;
every pixel outside `U` was not written by frames `F_b+1..N`, so it equals its value in `F_b`,
which equals its value in `N`). If `F_b = 0` (new or lost buffer) `U` = everything. This is the
same invariant the Wayland path relies on; the shared code already implements it, so the macOS
backend only reports `F_b` per surface.

**Proposition 4 (idle memory).** Steady memory for buffers is `n·M`. On Retina `M` is 4× the 1×
size (e.g. 1265×764 logical → 2530×1528 device → `M = 15.5 MB`, `2M = 31 MB`). This dominates
everything else aer owns (~3 MiB). After an idle period `τ` with no frame, the back buffer can be
freed: memory falls to `M`. Cost: the next frame has `F_b = 0` and must render fully, i.e.
`ρ·W·H ≈ 1.2 ms` at that size, once. Freeing after `τ = 1 s` caps that cost at 1.2 ms per
second of idleness turning into activity (< 0.12 % CPU even if activity restarts every second),
and halves idle memory. **Do it** on macOS. Wayland check (2026-12-08, Mutter): after 2 s of output
and 6 s idle, aer holds **one** `aer-shm` buffer. Mutter copies wl_shm buffers on commit and
releases them at once, so aer never allocates a second one and the trim would save 0 bytes. It
is not added to the Wayland path; compositors that hold buffers (Sway, KDE) are unmeasured here.

**Corollary 5 (pixel format).** aer's canvas is premultiplied ARGB8888 in native 32-bit words,
i.e. bytes B,G,R,A in memory on little-endian. IOSurface pixel format `'BGRA'` and Core Graphics
`kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little` describe exactly that layout, so
the renderer writes the surface directly with no conversion pass. Opaque windows set
`layer.opaque = YES` so the compositor may skip blending.

## 2. Frame pacing

Rendering more often than the display refreshes is wasted work: renders per second
`r = min(f_change, f)`. Linux gets the bound from `wl_surface.frame`. Options on macOS:

| Option | Idle cost | Threads | Availability |
|---|---|---|---|
| CVDisplayLink | callbacks every vsync while running | +1 thread | all versions, deprecated in 15 |
| `NSView.displayLink` (CADisplayLink) | none when paused | 0 | macOS 14+ |
| one-shot timer to `t_last + 1/f` | none when unarmed | 0 | all versions |

**Proposition 6.** With the one-shot timer armed only when a frame is pending and less than `1/f`
has passed since the last commit, renders per second ≤ `f`, idle wakeups = 0, and added latency ≤
`1/f` (the same bound as a vsync callback, since Core Animation composites at vsync regardless).
It needs no thread and no version check. **Choose the one-shot timer**, `f` from
`NSScreen.maximumFramesPerSecond`. Revisit CADisplayLink only if measured latency on hardware is
worse than kitty/Ghostty/Terminal.app.

## 3. Event loop and wakeups

Sources: PTY masters, window-server events (Mach port inside the CFRunLoop), timers (blink, key
repeat is native on macOS, frame pacing, synchronized-output timeout), SIGCHLD/SIGINT/SIGTERM,
config file changes.

**Proposition 7 (zero idle wakeups).** If every source is a blocking kernel wait (kqueue filters
for fds, timers, signals and vnodes; the window server's Mach port for events) and timers are
armed only while their effect is visible, a process with no input, no output and no visible
blink performs no wakeups. Proof: a wakeup requires a ready source; none is ready by assumption.

**Design.** One thread. The shared loop (`src/app/loop.c`) gets a kqueue backend with the same
API as epoll (fds, timers, signals, file watch). AppKit owns the thread's CFRunLoop; the kqueue
descriptor itself is pollable, so it is registered once as a `CFFileDescriptor` source in
`kCFRunLoopCommonModes`. A wakeup is: Mach message *or* kqueue readable → one `kevent(…, 0)`
drain → callbacks. Common modes keep PTY output flowing during live resize and menu tracking.

**Proposition 8 (syscalls per wake).** Linux: `epoll_wait` + work. macOS: `mach_msg` (run loop
wait) + `kevent` drain + work, i.e. one extra syscall per wake. Under a flood the PTY read
drains up to the existing budget per wake (shared code), so the overhead per byte is
`≤ 1 syscall / budget` → negligible (< 0.5 % at a 64 KiB budget: a syscall
costs ~1 µs, parsing 64 KiB at 270 MiB/s ~231 µs).

**Lemma 9 (no second thread for PTYs).** A reader thread would add one cross-thread wake (≥ 2
context switches) per batch on top of the main-thread wake that must happen anyway to render, so
it can only add work for a terminal whose parse and render run on the main thread. Single
thread is optimal under this design.

**Signals.** kqueue `EVFILT_SIGNAL` records delivery attempts even for ignored signals. SIGINT and
SIGTERM are set to `SIG_IGN` and observed via kqueue. SIGCHLD keeps its default disposition (an
ignored SIGCHLD would auto-reap children and break `waitpid` status). The kqueue filter still
reports it.

## 4. Text

**Rasterisation.** Core Text draws glyphs into an 8-bit alpha-only `CGBitmapContext`
(`kCGImageAlphaOnly`, 1 B/px), the same coverage format FreeType produces, so the cache, renderer
and blending are shared. Colour glyphs (Apple Color Emoji) are drawn into a BGRA premultiplied
context (Corollary 5), the `aer_glyph.color` path. Font smoothing (stem darkening) is off by
default, matching macOS ≥ 10.14 system defaults.

**Proposition 10 (rasterisation is off the hot path).** Glyph cache misses ≤ distinct
`(codepoint, style)` pairs seen, which is bounded by the working set (~100 for ASCII TUIs, a few
thousand for CJK). Each miss costs one Core Text draw (tens of µs). Each hit is the shared hash
lookup. So steady-state cost per frame is independent of the platform rasteriser. The ASCII fast
path is preserved because the rasteriser sits behind `aer_font_glyph`.

**Fallback.** `CTFontCreateForString` gives the system fallback chain per code point (the
fontconfig equivalent), cached per code point like Linux.

**Discovery cost.** fontconfig needs a match cache on Linux (~15–20 ms). `CTFontCreateWithName`
resolves through the system font server's in-memory database, so no aer cache file is needed on
macOS. To be measured.

## 5. Keyboard

macOS reports virtual key codes (`kVK_*`, layout independent, like evdev codes) and characters
from the active layout. A static 128-entry table maps `kVK_*` → evdev code, which reuses the
shared PC-101 base-key logic of the kitty protocol encoder. `charactersIgnoringModifiers` gives
`base`/`shifted`. Function and navigation keys map to the XKB keysym values the shared encoder
already uses. Text and IME go through `NSTextInputClient` (`insertText:`, `setMarkedText:`), which
map 1:1 onto the window interface's `ime_commit` and `ime_preedit`. The tables are pure C and
are unit-tested on Linux.

Option is Alt for the terminal (configurable later). Command is Super and stays reserved for
standard macOS shortcuts (⌘C, ⌘V, ⌘Q, ⌘W, ⌘T, ⌘N, ⌘,), mapped onto the existing key actions.

## 6. Dependencies removed or replaced on macOS

| Linux | macOS | Reason |
|---|---|---|
| Wayland + xdg-shell | AppKit `NSWindow` + `CALayer` | native window |
| xkbcommon (keysyms, names) | in-tree keysym constants + name table | no third-party library; the name table is tested against xkbcommon on Linux |
| FreeType + fontconfig | Core Text + Core Graphics | system rasteriser and fallback |
| epoll, timerfd, signalfd, inotify | kqueue (one fd, all filters) | kernel API |
| D-Bus notifications | `UNUserNotificationCenter` (needs a bundle id) | native |
| portal colour scheme | `NSApp.effectiveAppearance` KVO | native |
| wl_shm | IOSurface | zero copy (§1) |

No GUI framework beyond AppKit and Core Animation (which AppKit uses for every layer-backed view anyway).

## 7. Startup model

`T_first = T_dyld + T_appkit + max(T_shell, T_font) + T_window + T_render`. The Linux design already
overlaps shell spawn and font discovery with the compositor round trip; the macOS layer keeps
that ordering. `T_dyld` and `T_appkit` are fixed costs of every AppKit app (shared cache), so the
measurable target is "first frame within a few ms of a minimal AppKit app on the same Mac". To be
measured on hardware against Terminal.app, iTerm2, kitty, Alacritty, Ghostty and WezTerm (matched
window size, font and shell, interleaved runs, confidence intervals, METHODOLOGY.md).

## 8. Work order

1. **Done/in progress on Linux (verifiable here):** portable loop API (fds, timers, signals, file
   watch) with an epoll backend, used by the GUI and headless paths; xkbcommon removed from the
   shared code (in-tree keysyms and name table, tested against xkbcommon); `kVK_*` translation
   tables with tests.
2. **Rough port (written here, built on a Mac):** kqueue loop backend, `src/platform/macos/win_mac.m`
   (window, IOSurface presentation, keyboard/IME, mouse, scroll, clipboard, title, appearance),
   `src/font/font_ct.c`, CMake `APPLE` branch, app bundle.
3. **On hardware:** build, run the test suite, then optimise each macOS part against this model:
   first frame, idle footprint (`footprint`/`vmmap`), wakeups (`powermetrics`, Activity Monitor
   energy), throughput, latency (typometer-style), against the competitors above.

## 9. On-hardware checklist (first Mac session)

Prerequisites (owner): a Mac (Apple silicon and, if possible, one Intel), Xcode command line
tools (`xcode-select --install`), CMake and Ninja. A Developer ID identity is needed only for
signed release builds.

1. `CC=clang tools/aer-check.sh debug`, then `sanitize` and `release`. Expect the shared tests,
   `loop` (kqueue backend), `mackeys` (kVK values against Carbon) and `keymap` to pass. Fix
   compile errors in `win_mac.m`, `desktop_mac.m` and `font_ct.c`; they have never been compiled.
2. Run `build/aer-debug-clang/src/app/aer.app/Contents/MacOS/aer`. Check:
   - the first frame is upright (§1: `geometryFlipped`);
   - the traffic lights sit inside the bar, with no overlap with the icon (`inset_left`);
   - typing, ⌘C/⌘V, Option+L → `@` on a German layout, Ctrl+C, arrows, a Japanese IME
     composition, live resize with output running (`yes`), and full screen;
   - scrolling with a trackpad and with a wheel;
   - dark/light switching with `theme = system`;
   - notifications from inside the bundle.
3. Measure against §1–§7, interleaved, with confidence intervals (METHODOLOGY.md):
   - first frame (`AER_TRACE_STARTUP`) and idle footprint (`footprint aer`, `vmmap --summary`);
   - wakeups while idle and while typing (`powermetrics --samplers tasks`, Activity Monitor
     "Idle Wake Ups"), checking for 0 when idle with no blink;
   - throughput (`cat` of the frozen suite), input latency, and binary size;
   - the same workloads in Terminal.app, iTerm2, kitty, Alacritty, Ghostty and WezTerm.
4. Optimise each macOS part against its proposition. Record every change in
   `docs/benchmarks/mac/` with raw data, and accept a change only with evidence.

## 10. Measured on hardware (2026-12-08: Apple M2 Pro, macOS 26.6.2, AppleClang 21, Release)

Raw data and reproduction sources: `docs/benchmarks/mac/startup-2026-12-08/`,
`docs/benchmarks/mac/throughput-2026-12-08/`. The machine was in normal use (browser and other
apps running), so every comparison is interleaved and reported as a median.

**Build.** clang debug, ASan+UBSan and release: 15/15 tests, 0 compiler warnings. Port defects
found and fixed: TIOCSWINSZ on a never-opened slave (macOS refuses it and resets the size when
the last slave closes, so the parent now holds the slave across fork); a malformed `Setulc` in
macOS's ncurses 6.0 xterm-256color (cancelled in aer's entry); test assumptions about `/dev/fd`,
`ls` and canonical-mode backpressure (macOS discards a full canonical line instead of blocking).

**Startup (§7).** First frame, n = 15, interleaved with a minimal AppKit app that only opens a
window and commits one frame (`minimal_appkit.m`): aer median **125.1 ms** (p10 121.6, p90
132.7); minimal app median 139.1 ms. Of a bare app's time, `[NSApplication sharedApplication]`
(WindowServer connection, screen setup) is 58–63 ms and `NSWindow` creation ~40 ms. These are
fixed costs of any AppKit process. aer's own work before the window (config, shell spawn) is
~1 ms and the font ~4 ms, so overlapping more of it could save at most ~5 ms. Conclusion: startup
is at the platform floor.

**Idle memory (§1, Prop. 4).** Physical footprint (`footprint`) 21.7 MB = bare AppKit app 14.0 MB
+ one IOSurface frame 5.2 MB (window 100×30 cells at 2×) + ~2.5 MB for Core Text, the other
frameworks and aer's own heap (≈ 0.5 MB: glyph cache 349 KB, grid 99 KB, font 79 KB; the
256 KiB PTY write queue stays untouched and is not resident). The idle trim leaves exactly one
surface, as Prop. 4 predicts. `malloc_zone_pressure_relief` after the idle trim was tried and
returned nothing (live heap = dirty heap), so it was not kept.

**Idle wakeups (Prop. 7).** System Trace over 10 s of idle: 2 system calls in total, 0 wakeups
of the main thread after the trim timer; the residue (~1 context switch per second) is a
libdispatch worker thread inside the frameworks. Bare AppKit app: ~0.15/s. Prop. 7 holds for
aer's own code.

**Throughput.** `bench_core` (in-process parse): ascii 270–320, sgr 250–305, unicode 140–167,
scroll 173–307, holdout 326–339 MiB/s. Kernel PTY relay (`script -q /dev/null cat`):
≈ 123 MiB/s. A PTY read on macOS returns at most ~1 KiB (1015 B mean measured under `cat`).

**Proposition 11 (event probes are needed only after a non-kqueue wake).** `CFRunLoopRunInMode`
with `returnAfterSourceHandled` services exactly one source and returns. If that source was the
kqueue's `CFFileDescriptor`, no WindowServer message was received in that pass, so NSApp's event
queue holds exactly what it held before the wait. `aer_win_dispatch` drained it to empty, so it is
still empty, and both probes (`nextEventMatchingMask` with `dequeue:NO` before waiting, the drain
loop after) are no-ops that each run a full run-loop pass. Events can also enter the queue when
other AppKit calls run the run loop. aer makes such calls only when committing a frame, so the
flag `events_dirty` is set (a) after any wake that was not the kqueue alone, (b) after each
commit, (c) at creation. Under an output flood, window events therefore wait at most one frame
period, which is when their effect could appear on screen anyway. Microbenchmark
(`wake.m`, same PTY workload): direct `kevent` 102 MiB/s at 9.5 µs/wake; run loop +
`CFFileDescriptor` 97 MiB/s at 10 µs; plus both NSApp probes per wake **45 MiB/s at 22 µs**.
In aer (drain of 32 MiB `cat`, 12 interleaved rounds): ascii **41.9 → 64.8 MiB/s (+55 %)**,
scroll **46.9 → 62.6 MiB/s (+33 %)**. Keys typed during a flood reach the shell within 20 ms
(System Events keystroke while a 64 MiB `cat` runs; the line arrived 640 ms before the flood
ended).

**Proposition 12 (rejected: waiting on the kqueue directly after a kqueue-only wake).** Idea:
after a kqueue-only wake, `select()` on the kqueue for ≤ 200 µs instead of entering the run loop,
with a run-loop pass forced at least once per frame. Measured: ascii 63.5 vs 64.8 MiB/s,
scroll 60.6 vs 62.6 (same rounds as above), i.e. no gain within noise. Once the probes are gone,
the run loop's own pass costs about what a direct wake costs (the microbenchmark shows the same).
Not kept.

**Proposition 13 (single-thread serial bound).** A single thread that both relays and parses
spends `T ≥ N/B_pty + N/B_parse`. With `B_pty ≈ 100` MiB/s (cooked-mode relay floor measured by
`wake.m`) and `B_parse ≈ 300` MiB/s (ascii), 32 MiB takes ≥ 0.45 s, i.e. ≤ 75 MiB/s. aer takes
0.49 s (64.8 MiB/s), about 92 % of this bound with rendering on top. Exceeding it needs overlap: a
reader thread gives `T ≥ max(N/B_pty, N/B_parse)`, i.e. ≤ 100 MiB/s, at most +40 % on floods
and nothing for interactive use. That revises Lemma 9's scope: Lemma 9 holds per wake, but on
macOS the PTY's ~1 KiB read size makes the wake count `N/1 KiB` for any reader, so a thread could
only help by overlapping relay with parsing. Candidate, not done.

**Design D1 (proposed, not implemented): PTY reader thread, to reach Prop. 13's overlap bound.**
Written before implementing, per the optimisation loop's rule; to be built and measured on mains
power (the session ended on battery at 10 %, where timings are not trustworthy).
- *Shape.* One reader thread per session blocks in `read(master)` and appends to a bounded
  single-producer/single-consumer byte ring (1 MiB, power of two; head/tail `_Atomic size_t`,
  release on publish, acquire on consume). `aer_session_pump` takes bytes from the ring instead of
  calling `aer_pty_read`; everything else (parser, replies, writes, resize, `TIOCSWINSZ`) stays on
  the main thread. Read and write on the same fd from two threads is allowed by POSIX.
- *Wakes.* The reader signals the main loop (`EVFILT_USER` on the existing kqueue) only on the
  ring's empty → non-empty transition, tracked by an atomic flag the consumer clears before it
  drains. So main-thread wakes are at most one per pump, never one per 1 KiB read: this is what
  removes the `N/1 KiB` wake count from the main thread (the revised Lemma 9).
- *Backpressure (correctness).* When the ring is full the reader stops reading; the child then
  blocks in `write()` on the slave, exactly as today when the main thread is busy. The output side
  of a macOS PTY blocks rather than discards (only canonical *input* discards), so no byte is lost
  and memory stays bounded at the ring size.
- *EOF and teardown.* The reader publishes EOF/error with a release store after its last bytes;
  the consumer sets `s->eof` only after draining the ring, so the final output is never dropped.
  Close: main closes the master (the reader's `read` returns), then joins.
- *Idle cost.* A blocked `read` has no timer, so idle wakeups stay 0. The thread's stack is set
  to 64 KiB; the ring is touched only as far as output reaches it.
- *Expected effect.* Floods: `T ≥ max(N/B_pty, N/B_parse)`, at most +40 % (≈ 65 → ≤ 100 MiB/s).
  Interactive: one extra cross-thread handoff per echo, expected in microseconds; must not move
  key→commit p99 (8.5 ms now, i.e. a frame).
- *Acceptance.* Drain A/B (ascii, scroll; SUITE.md rule: CI lower bound > 1.05, no significant
  regression); key→commit p50/p99 not worse; idle main-thread wakeups still 0; footprint delta
  reported; TSan run over a flood plus resize plus exit; ASan/UBSan gates; a test that a child
  writing 4× the ring size loses no byte (checksum) and that the reader stops at a full ring.
- *Scope.* macOS first (the 1 KiB read size is the reason). Linux reads 4 KiB+ per call and
  Lemma 9 holds there, so Linux keeps the single-thread path unless measured otherwise.

**D1 outcome: rejected (E22).** Built, tested and measured in three variants; every one was
30–40 % *slower* on floods (e.g. ascii 73.9 → 43.2 MiB/s). Details in EXPERIMENTS.md E22.

**Proposition 14 (relay round-trip bound; replaces Prop. 13's overlap model).** The macOS PTY
buffers about q ≈ 1 KiB (E22 v4: a 200 µs pause per drained batch gave exactly one pause per
KiB). The writer blocks until the reader drains, so the stream moves in rounds of q bytes and
`T = (N/q) · L`, where L is one round: writer wake + write, reader wake + read, plus whatever the
reader does before its next read. Prop. 13 treated `B_pty` as a rate independent of the reader;
it is not, because L includes the reader's own wake. For aer at 64.8 MiB/s, L ≈ 1 KiB / 64.8 MiB/s
≈ 15 µs, of which parsing 1 KiB at ~300 MiB/s is ≈ 3.3 µs. A second thread can at best remove that
parse share, i.e. ≤ 15/(15 − 3.3) ≈ +28 %, and only if its own handoff costs nothing. Each handoff
adds a cross-thread wake (several µs), and v1–v3 measured the net as −30 to −40 %. So on macOS
the single-thread loop is the better design: the remaining levers are L's fixed parts (kernel
wakes), which aer does not control. **Bound recorded: aer's flood throughput on macOS is limited
by the kernel's ~1 KiB PTY round trip.** Not further optimised.

### 10.x Where each macOS metric stands against its bound (Apple M2 Pro, 2026-12-08)
Each row: measured value, the floor it is compared with, and why further work in aer cannot move
it materially. "Floor" means a cost outside aer's code, measured on the same machine.

| Metric | aer | Floor / bound | Evidence and argument |
|---|---|---|---|
| First frame | 125 ms median | 139 ms, minimal AppKit app | aer is under the platform floor; what remains is AppKit/WindowServer start-up. |
| Idle footprint | 21.7 MB | 14.0 MB AppKit + 5.2 MB frame | Refined 2026-12-09 (`heap -s`, `malloc_history -allBySize`, `footprint`): the heap holds 6.5 MB in ~35 000 nodes, almost all AppKit/Swift/Core Text objects from window, appearance, menu and font set-up. aer's own largest allocations: glyph cache 272 KB, PTY write queue 272 KB, grids 98 KB, font tables 64 KB, about 0.7 MB (~3 % of the footprint). The 5.3 MB IOSurface is the only frame (no second CPU copy). |
| Idle wakeups | 0 in aer's code | 0 | No timers; kqueue wake only on input (Prop. 11). |
| Flood throughput | 59–74 MiB/s | ~1 KiB PTY round trip (Prop. 14) | `T = (N/q)·L`; a reader thread only lengthens L (E22, −30 to −40 %). |
| Key → commit | p50 0.37 ms, p95 1.3–3.0 ms, p99 4.9–8.8 ms (fast typing, E27) | one 120 Hz frame (8.3 ms) | Was p95 7.3–8.6 ms: frame pacing delayed echoes (Prop. 15); the first commit after a key now skips pacing. aer's own work per keystroke is one damaged row (~50 µs render). |
| Binary size | 338 792 B stripped (arm64, -O3, -dead_strip) | 2 MiB stretch goal | 214 KB is code; -O2 saves 16 KB (one 16 KiB page) and risks the vectorised paths, so not taken. The .app is 352 KB. |
| Warm full frame | 0.26–0.34 ms (scale 2) | — | `aer_blend_mask` is ~90 % and branch-free and vectorised (E20), over tight boxes (E21); 16-bit lanes lose (E23). Rendering is damage-driven per row, so this cost is not the largest term of any user-visible metric above: stop condition met. |

Conclusion for this machine: every measured user-visible metric is at, or within a frame of, a
cost outside aer's code. Further gains need a different platform contract (e.g. a larger kernel
PTY buffer) or new metrics (e.g. power per hour of typing, not yet measured). This is a claim
about this Mac and these metrics only, not about other terminals: the competitor comparison is
not yet run (it takes over the screen and has to be scheduled with the owner).

### 10.y Hardware checklist and terminal comparison (2026-12-08, owner-approved screen session)
Comparison: 32 MiB `cat` timed inside each terminal (`zsh -f`, 5 interleaved rounds ascii, 3
unicode; each app at its own default window size and profile, so treat as indicative), raw data
and harness in `docs/benchmarks/mac/compare-2026-12-08/`. macOS 26.6.2, Terminal.app 2.15,
iTerm2 3.7.7, aer release at 6735b4d.

| Workload | aer | Terminal.app | iTerm2 |
|---|---|---|---|
| ascii | **78.6 MiB/s** (407 ms) | 19.9 MiB/s (1611 ms) | 10.2 MiB/s (3141 ms) |
| unicode | **38.6 MiB/s** (829 ms) | 17.7 MiB/s (1804 ms) | 2.0 MiB/s (16 372 ms) |

Checklist (scripted with System Events and a CoreGraphics event tool):
- ⌘C: drag-selecting `COPYME-12345` and ⌘C put exactly that text on the clipboard. ✔
- ⌘V, live resize: see STATUS (checked earlier). ✔
- Trackpad-style scrolling (pixel-unit scroll events): scrolls back through scrollback. ✔
  Rate fixed (2026-12-09): the GUI moves 3 rows per "line" and precise deltas are points, so
  `dy / 10` gave 0.3 rows/point, ~4× the finger at 13.5 pt cells (800 pt of synthetic scrolling
  moved ~240 rows). Now `lines = dy / (3 · cell_pt)`, cell height from the cursor rect (rounded up
  to whole points, ≤ 4 % slow): the same 800 pt moved 56–57 rows, predicted 800 / 14 = 57.1.
  Owner on a physical trackpad: "moves with the finger but jagged". Cause: the view moved only in
  whole lines of 3 rows, so it jumped 3 rows at a time. Fixed in `gui.c` (shared): scrollback
  scrolling accumulates rows and moves one row as soon as it is whole; mouse reports and
  alternate-scroll arrows keep per-line steps. Check: 7 pt events moved the top line 270 → 269 →
  268 → 267, one row per 14 pt. Wheel notches (1.5 lines = 4.5 rows) now alternate 4 and 5 rows.
- Notifications (2026-12-09, owner reported "no banner"): permission authorised, alerts on, banner
  style; requests are accepted and macOS lists them as delivered (Notification Centre). A Focus
  mode was active in the menu bar during both checks, which suppresses banners. aer's side works.
  Owner re-check with Focus off: banner appeared. ✔ Owner re-check of one-row scrolling on a
  physical trackpad: smooth. ✔
- Intel Macs (2026-12-09): x86_64 build (`-DCMAKE_OSX_ARCHITECTURES=x86_64`) compiles with no
  warnings, passes 16/16 tests under Rosetta 2, and the GUI starts and runs a shell (`uname -m`
  = x86_64). Native Intel hardware: not available (performance not measured there).
- Full screen: **was missing** (no menu item, so ⌃⌘F did nothing). Fixed: standard Window menu
  with Minimize ⌘M and Enter Full Screen ⌃⌘F. Shell size 31×107 → 82×274 → 31×107. ✔
- Dark/light: with `theme = system`, aer switches live within 2 s both ways. ✔ (Default theme is
  `dark`, which correctly ignores the system setting.)
- Composed input (dead keys ⌥E E, ⌥U O through `setMarkedText`/`insertText`): shell received
  `x é ö y` as exact UTF-8. ✔
- Japanese IME (Kotoeri Romaji, enabled for the test with owner approval, disabled afterwards):
  **three defects found and fixed** in `win_mac.m`:
  1. `markedRange` returned length 1 and `selectedRange` "not found": the input method ignored
     Space (convert). Now the real composition length and selection are reported.
  2. `unmarkText` discarded the composition; AppKit's contract is to accept it. Now committed.
  3. The input method commits asynchronously, sometimes inside the next keyDown, where the text
     was appended to that key (e.g. Return) and dropped; and on an input-source change it sometimes
     never committed, then inserted "" on the next key. Now a composition's commit is sent at once,
     and aer commits (then discards the IME's copy) on
     `NSTextInputContextKeyboardSelectionDidChangeNotification`, as text views do.
  Result: `nihon` Space Space Return `y`, then switch to ABC: shell received `x日本y` in every
  run where the input method was active (4/4 and earlier 2/2; no loss, no duplication). TextEdit
  on the same synthetic sequence kept its text too (reference).
- Notifications: the bundle carried only the linker's executable signature, and the notification
  centre answered UNErrorDomain 1. Fixed: the build now ad-hoc signs the bundle (identifier
  `dev.aer.terminal`), and authorisation/delivery errors are reported on stderr instead of being
  dropped. Delivery itself is not confirmed: macOS now records notifications as not allowed for
  aer (the first-use prompt did not surface, likely due to an active Focus mode); enable aer in
  System Settings → Notifications to confirm.
  2026-12-09: with the owner's approval aer was allowed in System Settings → Notifications; an
  OSC 777 notification from an unfocused aer is now accepted by the notification centre with no
  error. No banner was seen because a Focus mode was active (not changed); delivery to the screen
  is therefore accepted-but-unseen.

### Prop. 15 — pacing from the last commit costs a key's echo up to one refresh (2026-12-09)
Model: the compositor shows the newest committed surface at each vsync, vsyncs at `V_k = V_0 + kP`
(P = 8.33 ms). aer paced commits as `c_next ≥ c_prev + P`. Let a key's echo be ready at time
`e` with `c_prev < e < c_prev + P`.
- Immediate commit at `e`: shown at `min{V_k > e}` (a newer surface replaces a not-yet-shown one).
- Paced commit at `c_prev + P`: shown at `min{V_k > c_prev + P}`.
The interval `(e, c_prev + P]` is shorter than P, so it contains at most one vsync, and it
contains one with probability `(c_prev + P − e)/P` for a uniform vsync phase. When it does, the
paced echo is shown one refresh later; otherwise both appear at the same vsync. So the expected
extra visible delay is `(c_prev + P − e)`, the whole wait, and it is never negative: an
immediate commit is never later. Cost of skipping pacing for the first commit after each key:
at most one extra commit per key event (bounded by the key rate), each a one-row damaged
render (~50 µs). Floods without keys keep the pacing unchanged, so Prop. 11 and Prop. 14 hold.
Measured (E27): p95 key → commit 7.3–8.6 ms → 1.3–3.0 ms, better in 6 of 6 interleaved rounds
(sign test p = 0.031), p99 better in 6 of 6.

### Key latency after E27: decomposition and bound (2026-12-09)
Method: the child is `echots` (raw-mode echo that logs when it read each byte and wrote its echo);
a temporary probe in `gui.c` logged key handled and echo read (same `CLOCK_MONOTONIC`); aer
launched through LaunchServices (`klabo.sh`), 300 keys held 40–100 ms (`keysh.c`). Floor:
`ptyrt.c`, a bare PTY + `cat` round trip without a terminal.
| Segment (p50 / p95 / p99) | ms |
|---|---|
| key handled → child reads it (kernel + child scheduling) | 0.04 / 0.73 / 2.97 |
| child writes echo → aer reads it (aer's wake) | 0.10 / 0.24 / 1.78 |
| aer: key → echo read, whole round trip | 0.17 / 0.57–0.60 / 1.6–2.6 |
| bare PTY + `cat` round trip (floor) | 0.06 / 0.41–0.50 / 1.3–9.9 |
| echo read → commit (render) | 0.19 / 0.38 / ≤ 1.1 |
The round trip matches the floor at p95/p99; the 0.1 ms at p50 is the run-loop wake (Prop. 12
rejected the alternative). Rendering adds ≤ 1.1 ms at p99. No aer-side term remains above the
platform's. Caution for later runs: processes started in the background from the agent's shell
run at nice 5 (their children too), which lengthened the child's tail to 12–20 ms; all latency
A/Bs so far used the same launcher for both arms, so E27's comparison stands, but absolute
latency must be measured through `open` (nice 0, as a user launches it).

### Unicode floods: is aer the limit? (2026-12-09)
Question: the comparison measured unicode at 38.6 MiB/s vs ascii 78.6, so is aer's own work the
bound for unicode? Evidence:
- Core alone (`bench_core`): ascii 281 MiB/s (3.6 ms/MiB), unicode 151 MiB/s (6.6 ms/MiB).
- In the GUI (`AER_TRACE_STARTUP`, 98 MiB): both workloads read ~1 KiB per read (98 304 reads,
  avg 1015 / 1012 B): Prop. 14's round trip holds for both. aer's busy time (pump + render) is
  0.61 s ascii, 1.12 s unicode, about 40 % of wall time; the Time Profiler (519 samples over a
  64 MiB unicode flood) shows aer's main thread on CPU about a third of the run.
- Same batch, 4 interleaved runs of 64 MiB each (`throughput-2026-12-09/cooked-vs-raw.txt`):
  unicode cooked 1.18–1.78 s vs ascii cooked 1.55–2.25 s; a raw child tty changes neither
  clearly. Background load (browser ~230 % CPU) makes run-to-run spread 2×.
**Corrected the same day on a quiet machine (EXPERIMENTS "Quiet-machine re-baseline"): there is a
real unicode penalty, 64.8 vs 94.6 MiB/s, and aer's parse is ~half of unicode wall time; the
loaded-machine conclusion below is withdrawn.** Original (loaded) conclusion: no reproducible unicode-specific penalty; the 2× gap in the comparison is within this
machine's noise between runs. By Prop. 14, `T = (N/q)(L + a(q))` where `a(q)` is aer's work per
read: aer's share is ~1/3, so a 20 % faster unicode parse would give at most ~7 % throughput,
below the 1.05 CI-bound acceptance rule at the present noise; not attempted. Revisit on a quiet
machine.
