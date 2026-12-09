# Engineering status
## Goal 2026-12-08, session 2: first Mac hardware session (Apple M2 Pro, macOS 26.6.2, AppleClang 21)
Blocker B-MAC is **lifted**: the macOS port builds, passes and runs. Details and all numbers in
`docs/engineering/MACOS-PORT.md` §10; experiments E20–E21 in `docs/performance/EXPERIMENTS.md`.
- **Commits (local, not pushed):** `d5f1d86` first build/run (PTY slave held across fork,
  terminfo `Setulc@`, test platform assumptions); `4b4b45a` Prop. 11 event-probe skip (drain
  +55 % ascii, +33 % scroll); `fd7881d` E20 branch-free vectorised glyph blend (+12–17 % warm
  frame); `cadd333` E21 Core Text glyphs cropped to ink (+10.5 % unicode, +11.8 % sgr).
- **Gate (macOS):** AppleClang debug, ASan+UBSan, release: 16/16 tests, 0 compiler warnings.
  No GCC on macOS (`gcc` is Apple clang). Linux gcc/clang gates and a Linux A/B of E20 are owed
  (E20 changes the shared renderer; x86-64 SSE2 now vectorises the loop per the compiler remark).
- **Measured (release):** first frame median 125 ms vs 139 ms for a minimal AppKit app (platform
  floor); idle footprint 21.7 MB = 14.0 MB AppKit floor + 5.2 MB frame + ~2.5 MB; idle: 0 main-thread
  wakeups; key→commit p50 0.23 ms, p95 1.8 ms, p99 8.5 ms (one 120 Hz frame); drain 64.8 MiB/s
  ascii, ~92 % of the single-thread bound (Prop. 13).
- **Rejected with data:** malloc pressure relief at idle; direct kqueue wait after hot wakes
  (Prop. 12); forced vectorisation width (screening).
- **Live checks done:** window, traffic lights, Retina text, truecolor prompt, neofetch; typing
  at idle and during a 64 MiB flood (keys arrive within 20 ms); ASan GUI run clean.
- **Checked on hardware (scripted via System Events):** ⌘V pastes the clipboard into the shell
  (`echo PASTE_OK > file` arrived intact); window resize to 600×400 pt reaches the child
  (`stty size` 31 107 → 25 89).
- **Checked on hardware (owner-approved screen session):** ⌘C, full screen (fixed: Window menu),
  dark/light with `theme = system`, dead-key composition, pixel scrolling; comparison: aer 78.6 /
  Terminal.app 19.9 / iTerm2 10.2 MiB/s ascii, 38.6 / 17.7 / 2.0 unicode (MACOS-PORT.md §10.y).
- **Owner sign-off (2026-12-09):** the Apple Silicon port is confirmed complete and optimised;
  goal closed. Remaining ideas (run-based printing) stay recorded in EXPERIMENTS as optional.
- **Scope decision (owner, 2026-12-09):** the Mac target is Apple Silicon only; no Intel Mac is
  available or required, and the owner considers Linux performance settled. Linux timing of E20
  and native Intel measurements are closed as out of scope (x86_64 build still passes 16/16
  under Rosetta; GCC Linux builds keep the pre-E20 blend loop).
- **E22 (reader thread, D1) rejected:** built in full and measured on AC power; three variants were
  30–40 % slower on floods. The macOS PTY moves ~1 KiB per writer/reader round trip (Prop. 14),
  so flood throughput is bounded by the kernel round trip; the single-thread loop stays.
- **2026-12-09, owner asked to keep optimising the Mac:** E25 (menu separator, start-up) and E26
  (20 µs read retry, floods) rejected with data; `5bcfa00` E27 accepted: the first commit after a
  key skips frame pacing (Prop. 15), key→commit p95 8.1 → 2.1 ms, 6/6 rounds. Idle memory: aer's
  own heap is ~0.7 MB of 22 MB. Key latency decomposed after E27 (MACOS-PORT "Key latency after
  E27"): aer's round trip equals the bare PTY floor; stop condition met for input latency.
  Quiet-machine re-baseline: floods are not at the kernel floor (ascii 94.6, unicode 64.8 vs bare
  ~165 MiB/s); unicode parse is the gap. E28 (ThinLTO) and E29 (dirty mark per run) rejected;
  E30 (branch-free UTF-8 decode) −16 %, rejected. Counter attribution (EXPERIMENTS E30 section):
  no dominant term (≈48 % useful, 31 % back end, 18 % bad speculation); remaining wins < 6 % end
  to end, below the acceptance rule. Stop condition met for unicode parse.
- **Next:**
  1. Remaining hardware checklist above.
  2. Linux: gates pass in a Colima VM (gcc/clang × debug/ASan+UBSan, 18/18). E20's Linux effect is
     open: the VM is too noisy to decide (EXPERIMENTS.md, 2026-12-09); measure on native Linux.
- **Environment notes:** miniforge's `tic` segfaults (CMake now prefers /usr/bin/tic); a hook
  requires `uv run python` instead of `python3`; xctrace leaves launched targets stopped (kill them).

## Goal 2026-12-08 (owner /goal): port everything to macOS, as light and fast as Linux
Method (owner): model the costs mathematically, prove the optimal design, build the rough
version, then optimise every macOS part until it is on par with Linux.
- **Model and proofs:** `docs/engineering/MACOS-PORT.md`. It covers zero-copy IOSurface
  presentation (Prop. 1), a lower bound of 2 buffers (Lemma 2), buffer-age repair exactness
  (Prop. 3), idle buffer trimming (Prop. 4), the pixel-format identity (Cor. 5), one-shot frame
  pacing (Prop. 6), zero idle wakeups (Prop. 7), syscalls per wake (Prop. 8), single-thread
  optimality (Lemma 9), the glyph cache off the hot path (Prop. 10), and a startup model. Every
  macOS number there is a model input, not a measurement.
- **Commits (all local, base 5633bfb):**
  - `3f1e367` M1-mac: cost model; portable loop `src/app/loop.{h,c}`. It handles fds, timers,
    signals and one file watch, on epoll+timerfd+signalfd+inotify for Linux and a single kqueue
    for macOS. The GUI and headless paths no longer call timerfd, signalfd or inotify themselves.
  - `14e4d94` M2-mac: in-tree keysyms and names (`src/app/keysym.{h,c}`); xkbcommon is now used
    only by the Wayland backend. macOS key tables (`src/platform/macos/mackeys.{h,c}`).
  - `3491f3c` M3-mac:
    - `desktop.h` interface (D-Bus implementation in `src/platform/linux/dbus/desktop_dbus.c`);
    - shared glyph cache `src/font/gcache.h`;
    - `aer_win_state.native_controls` / `inset_left` (macOS traffic lights inside aer's bar);
    - macOS PTY spawn: fd list from `proc_pidinfo` instead of `close_range`, `LC_CTYPE=UTF-8`
      when no locale variable is set, `posix_openpt` without `O_CLOEXEC`.
  - Next commit, M4-mac rough port:
    - `src/platform/macos/win_mac.m`: AppKit window, IOSurface layer, one-shot pacing, kqueue as a
      CFFileDescriptor in common modes, NSTextInputClient, pointer, scroll, pasteboard, title,
      appearance;
    - `src/platform/macos/desktop_mac.m` (appearance KVO, UserNotifications);
    - `src/font/font_ct.c` (Core Text);
    - CMake APPLE branches and `packaging/macos/Info.plist.in`;
    - macOS key defaults via `AER_KD` (Command shortcuts);
    - `/proc` replacements (cwd, footprint, test fd dirs).
- **Verified on Linux:**
  - **Gate:** gcc and clang × debug, sanitize and release, 18/18 tests, 0 warnings.
  - **test_loop:** fd add/mod/del and duplicate refusal, one-shot, repeating, disarmed and
    re-armed timers, signals delivered as callbacks with SIGCHLD not auto-reaped, file watch
    (create, in-place write, atomic rename, then a write to the replacement).
  - **test_keysym:** every constant, canonical name (ASCII, Latin-1, F1–F35, KP_0–9), alias,
    case-insensitive form, `to_lower` and `to_utf32` checked against xkbcommon.
  - **test_mackeys:** 120 kVK rows checked against `linux/input-event-codes.h`; for text keys,
    `pc101(evdev(kvk))` checked against the US character; modifier device bits.
  - **test_keymap:** the macOS defaults parse with no conflicts, and ⌘C/⌘V/⌘T/⌘W/⌘= and ⇧⌘]
    resolve.
  - **Live ASan GUI:** key-replay timers, config reload by rename, the system scheme through
    `desktop.h`, search, tabs. LSan shows only the fontconfig baseline.
  - **gcache refactor:** neutral. Pixel checksums are identical, and callgrind shows −0.004 %
    Ir (`docs/benchmarks/mac/`).
  - **Type checks:** kqueue loop and macOS `pty.c` against scratch declarations of the Apple
    APIs (syntax and types only).
- **Shim type check (2026-12-08):** `win_mac.m`, `desktop_mac.m`, `font_ct.c` and `gui.c`
  (`__APPLE__`) pass `clang -fsyntax-only -Wall -Wextra -Wshadow -Wconversion` with 0
  diagnostics. The Apple declarations used are scratch stand-ins written from Apple's docs, not
  the SDK. This catches syntax and type errors in aer's code, not wrong API signatures or
  behaviour.
- **Wayland idle buffers:** Mutter keeps one `aer-shm` buffer at idle, so the Prop. 4 trim would
  save nothing there (MACOS-PORT.md §1).
- **Not verified (blocker B-MAC: no Mac, no SDK, no Mach-O linker here):** `win_mac.m`,
  `desktop_mac.m` and `font_ct.c` have never been compiled. The whole macOS runtime is
  unexercised, including the kqueue backend, Core Text metrics, IOSurface orientation (the
  layer is `geometryFlipped`), IME, live resize and the traffic-light inset. None of it is
  claimed to work.
- **On-hardware plan:** see MACOS-PORT.md §9.
- **Next (Linux-verifiable while B-MAC stands):**
  - idle buffer trim on Wayland too (Prop. 4);
  - P1c-3 underlines, P1c-4 OSC 8, P3 graphics (shared core, so these benefit macOS as well).

## Goal 2026-12-07 (owner /goal): production-ready aer for Linux and macOS, terminal only
Supersedes the v1.0 freeze below (its R-phases stay valid evidence). Audit:
`docs/engineering/AUDIT-2026-12-07.md` (feature matrix, blockers, work order P1–P5).
- **Current phase P1 (core protocols, no new dependencies).**
  - **P1a kitty keyboard protocol + modifyOtherKeys (done, lead):**
    - Core: per-screen flag stacks (16 entries, oldest evicted), push/pop/set (modes 1–3)/query.
      XTMODKEYS `CSI > 4 ; n m` and XTQMODKEYS `CSI ? 4 m`.
    - Encoder `aer_key_encode_event` (`src/app/input.c`): flags 1/2/4/8/16 per the spec (fetched
      2026-12-07): legacy Enter/Tab/BS, F3 as `13~`, keypad and PUA codes, modifier keys with
      their own bit, lock bits only under flag 8, PC-101 base-layout key from evdev codes,
      associated text. modifyOtherKeys levels 1 and 2 (`CSI 27 ; m ; code ~`).
    - Wayland now emits release and repeat (`include/aer/key.h`). The GUI forwards a release only
      if that key's press went to the PTY.
    - Not done: hyper/meta modifiers; when one of a pair of modifier keys is released while the
      other is held, its bit is cleared (spec: kept).
  - **P1b colour queries and theme reporting (done, lead):**
    - OSC 4/10/11/12 set and `?` query, with replies that mirror the BEL/ST terminator.
      OSC 10 chains to 11/12. OSC 104/110/111/112 reset; RIS clears.
    - Specs accepted: `rgb:` (1–4 hex digits) and `#` forms. X11 colour names are not supported.
    - `CSI ? 996 n` and mode 2031 (`CSI ? 997 ; 1|2 n` when darkness changes).
    - The GUI feeds the theme as base colours. A pane with overrides draws with a private palette,
      padding included.
    - **Policy change:** colour queries were deliberately unanswered before; the goal requires
      them. Replies contain only stored colours and are built from no stream bytes (hostile
      test). Response queue: 256 B → 1 KiB.
  - **Evidence:**
    - gcc/clang × debug/sanitize/release 13/13, 0 warnings.
    - Exact-byte tests for every flag (spec examples marked), plus a 32-flag × mods × action ×
      cap sweep with no overflow and no C0 inside CSI.
    - fuzz_term 91 s / 743,765 runs (keyboard) and 91 s / 464,675 runs (colours), both clean.
    - ASan GUI replays: keys → `CSI 99;5u`, `CSI 27u`, `CSI 13;2u`, `a`, `CSI 120;3u`. Colour
      replies were correct, and an OSC 11 `#204060` frame dump plus a green palette-1 override
      were verified. LSan: fontconfig baseline only.
    - A bug the GUI check found and fixed: the theme report was pushed with a trailing NUL.
      Reply tests now compare lengths.
  - **Cost:** stripped gcc release 305,976 → 322,360 B (+16 KB, page-rounded); about +2.9 KB per
    terminal. No parser hot-path change (only the OSC terminator is stored).
  - **Not verified:** real key release from a compositor (the replay sends presses only). Needs
    the owner to run `kitten show-key -m kitty` or nvim/Claude Code inside aer.
  - **P1d DCS (done, lead):**
    - DCS strings are collected (4 KiB, ST only, CAN/SUB abort; C0 dropped) and dispatched.
    - DECRQSS answers SGR, DECSTBM, DECSCUSR and DECSCL. XTGETTCAP answers Co/colors/RGB/Tc/Ms/
      Se/Ss/Sync/BE/BD with constant values.
    - Unknown requests get `DCS 0 $ r ST` or `DCS 0 + r ST`. **The requested name is never echoed**
      (xterm does echo it), so no stream bytes reach the child's input. Other DCS (Sixel…) stays
      silently consumed.
    - Evidence: test_dcs (exact replies, CAN abort, overlong, no echo); hostile allowlist extended
      by the two constant DCS replies; gate 6 builds 13/13, 0 warnings; fuzz_term 91 s / 423,124 runs clean.
  - **P1e minimal D-Bus client (nt-linux wrote it in worktree `agent-a162d5c375af2a2d5`; lead
    built, fixed, reviewed and integrated):**
    - `src/platform/linux/dbus/`, no libdbus. Lazy, non-blocking, driven by the event loop. SASL EXTERNAL then
      Hello; Notify (NO_REPLY_EXPECTED); portal `ReadOne`, falling back to `Read`; `AddMatch`
      for `SettingChanged`.
    - Bounds: 1 MiB messages, 64 KiB header fields, nesting depth 16, 8 pending and 8 queued
      calls, 256 KiB send buffer. Reconnects are rate-limited to one per 5 s.
    - The agent could not build anything (permission-classifier outage), so the code arrived
      untested. Its worktree base was an older ancestor (6e6c9af); the new files were copied onto
      main with no conflicts.
    - **Module defect the lead fixed:** the `a{..}` array skip measured the element signature on
      its own, so every `a{sv}` failed validation, including our own Notify.
    - Test defects fixed: a buffer reused after a deliberately failed build, a memmem over-read,
      hand-computed Notify bytes with misplaced padding (checked against the D-Bus alignment
      rules), and a FIFO-order expectation.
    - Known gaps (from the agent, checked by reading the code):
      - no handshake timeout (a silent bus leaves the connection waiting, without spinning);
      - notification body markup is not escaped (a server with markup support may render tags);
      - replies are not checked against the sender;
      - ignored messages get header validation only.
  - **P1f notifications and progress (lead):**
    - Core: OSC 9 (ConEmu codes 1–12 excluded), OSC 777;notify and OSC 99 (i/d/p/e, chunked by
      id, base64). Text is sanitized like titles and capped at 256/1024 B
      (`aer_term_take_notification`). OSC 9;4 progress (`aer_term_progress`; RIS clears).
    - GUI: a progress hairline on the tab pill. On the active red pill it is drawn in the pill's
      ink, and an error there is a solid line: a screenshot showed red-on-red was invisible.
    - Settings:
      - `terminal.notifications` = unfocused (default) | always | never, on the Privacy page;
      - `appearance.theme` gains `system`: it starts dark and follows the portal (watch started
        after the first frame, never on the startup path), with live repaint, mode 2031 reports
        and base colours updated.
    - **Evidence:**
      - gcc/clang × debug/sanitize/release 15/15 (new `dbus` and `dbus_live`), 0 warnings.
      - fuzz_dbus 121 s / 12.38 M runs (seeded with built messages, 599 edges) and fuzz_term
        91 s / 388,603 runs, both clean.
      - Live session bus under ASan, captured with dbus-monitor: `ReadOne(appearance,
        color-scheme)` after the first frame, and `Notify("aer", 0, "dev.aer.terminal", "aer
        test", body, [], {desktop-entry, urgency}, -1)` forwarded by GNOME Shell.
      - Tab screenshots: inactive 60% (red) and error 30% (danger) bars both visible, and so is
        the active pill.
    - **Not verified live:** switching the desktop to light (the owner's setting was not
      changed; the fake-server tests cover parsing and the callback). A `NotificationClosed`
      came about 1.5 s later, close to when the test process exited; the cause is not
      established.
    - **Cost:** stripped gcc release 322,360 → 351,288 B (+28.9 KB; dbus.c compiled `-Os`, its
      .text is 15 KB). The default config does no new startup work; startup and PSS were not
      re-measured.
  - **P2a primary selection (lead, done):**
    - `zwp_primary_selection_v1` is bound when offered. The clipboard and primary share one
      selection table, plus the existing blob, bounded-send and paste machinery
      (`src/platform/linux/wayland/wayland.c`).
    - API: `aer_win_set_selection(w, AER_SEL_CLIPBOARD|PRIMARY, …)` and
      `aer_win_request_paste(w, which)`. A primary paste falls back to the clipboard when the
      compositor lacks the protocol (the previous middle-click behaviour).
    - GUI: a drag release, double-click or triple-click sets primary; middle-click pastes primary;
      a paste from a stale selection is aborted only for that selection.
    - Evidence:
      - gate 6 builds 15/15, 0 warnings;
      - live on GNOME/Mutter (ASan): a triple-click in aer was read back by `wl-paste --primary`
        as `alpha beta gamma`, and an external `wl-copy --primary` text reached the PTY on a
        replayed middle-click;
      - stripped size +80 B.
    - The clipboard path was not re-tested live (doing so would overwrite the owner's
      clipboard); its code is now the shared path that the primary test exercised.
  - **P2b input methods, text-input-v3 (lead, done):**
    - On enter aer sends enable, `content_type(none, terminal)`, the cursor rectangle and commit;
      on leave, disable and commit, which also clears the composition.
    - Commit text goes wherever typed text goes (pane, search bar or Settings field).
    - Commit and preedit text are capped at 1 KiB, cut on a UTF-8 boundary, with C0/DEL/C1
      removed (`ime_dup`), so an input method cannot inject control sequences.
    - Preedit is drawn at the focused cursor (underlined, with a caret, shifted left at the right
      edge). The cursor rectangle is sent only when it changes.
    - Replay tokens `pre:TEXT` and `cm:TEXT` were added to `AER_DEBUG_KEYS`.
    - Evidence:
      - gate 6 builds 15/15, 0 warnings;
      - `WAYLAND_DEBUG` on GNOME shows enter → enable/content_type(0,13)/rect/commit → done(1);
      - ASan replay: the preedit `にほんご` was drawn (screenshot), and the commit `日本語`
        reached the PTY, after which the composition cleared;
      - standalone ASan/UBSan check of `ime_dup` (controls, C1 CSI, NBSP kept, 1 KiB boundary
        cut).
    - Cost: text +7.0 KB, data +0.7 KB; stripped file 351,368 → 363,736 B (the rest is page
      alignment).
    - **Not verified:** typing through a real IME engine (no engine is configured here, and keys
      cannot be injected through the compositor). With text-input enabled, ibus on Mutter sees
      keys first. Other terminals such as foot and kitty use the same model. The owner should type
      normally and with an IME (for example ibus-anthy) once.
  - **P2c bell attention via xdg-activation (lead, done):**
    - A BEL while the window is unfocused requests attention once per unfocused period: an
      activation token for our surface, then `activate` without an input serial, so focus is not
      taken.
    - Evidence: gate 6 builds 15/15, 0 warnings. A two-window run on GNOME, with WAYLAND_DEBUG on
      the unfocused one, shows leave → two BELs → one get_activation_token/commit → done →
      activate, and no focus change.
    - There is no visual or audible bell yet (by design: nothing unnecessary).
  - **P1c design done:** `docs/engineering/P1C-DESIGN.md` (9dd3854).
    - It uses a row metadata word, the EXT cell bit (23), a decoration slab plus history spans,
      and an OSC 8 table. The cell stays 12 B and `sbline` 16 B.
    - Owner decisions remain open in §8. The lead accepted steps 1–2 with the interim choices
      proposed there. E19b rebases after step 1.
  - **P4a copy mode (lead, done):**
    - `keybindings.copy-mode` defaults to ctrl+shift+space.
    - Keys:
      - movement: hjkl and the arrows; w/b/e (word classes blank/word/other, crossing line
        ends); 0/Home, ^, $/End; g/G; H/M/L; ctrl+u/d/b/f and PgUp/PgDn;
      - v and V for character and line visual; y or Enter copies to the clipboard and primary
        (with no visual selection, the cursor line);
      - Escape (leaves visual first) and q or ctrl+c leave.
    - It works over history and the screen (screen only on the alternate screen). The view
      follows the cursor; a hollow red cursor and a red `COPY` / `VISUAL` / `VISUAL LINE` label
      mark the pane.
    - Keys and IME text never reach the program while copy mode is on.
    - Selection fix: a selection reaching the line end drops trailing blanks, so a line yank on a
      blank line no longer copies spaces.
    - Evidence:
      - gate 6 builds 15/15, 0 warnings;
      - ASan replays read back through the primary selection: `k k w v e e y` → `beta-gamma (`;
        `k V j y` → `last line`; `k $ b b v 0 y` → `l`;
      - screenshots of the copy cursor, the visual-line highlight and the label;
      - the owner's clipboard was saved and restored byte-identical (text/plain;charset=utf-8).
    - Cost: text +8.0 KB, including P2c.
  - **P4b command palette (lead, done):**
    - `keybindings.command-palette` defaults to ctrl+shift+p.
    - It is a centred popover (shares the menu code) listing every keybinding action with its
      shortcut. Typing filters, case-insensitive: substring matches first, then subsequence
      matches. Up/Down/Tab/PgUp/PgDn move, Enter or a click runs, Escape closes.
    - It works from the Settings tab (it leaves Settings first, unless the action is Settings).
    - The key actions moved from `on_key` into `run_action(g, p, id)`, which shortcuts and the
      palette share.
    - Evidence:
      - gate 6 builds 15/15, 0 warnings;
      - ASan replays: `spl` → the 3 split actions with their shortcuts (screenshot);
        `new tab` + Return opened tab 2 (screenshot);
      - the context menu still renders and navigates (screenshot).
  - **P4c quick select (lead, done):** `keybindings.quick-select` defaults to ctrl+shift+e.
    - Scans the visible rows (soft-wrapped lines joined) for URLs (`scheme://`), IPv4 with an
      optional port, hex hashes (7–64 chars with both digits and a–f) and paths containing `/`.
      Trailing `.:!?` are trimmed. Up to 26 matches, labelled from the bottom up (a s d f …).
      Each label overlays the match's first cell, and the match is underlined in the accent colour.
    - A label copies the match to the clipboard and primary; any other key cancels. Lone modifier
      presses are ignored. Search, copy mode and the palette close it, and so do a focus change
      or closing the pane.
    - Evidence: gate 6 builds 15/15, 0 warnings. ASan replay: screenshot of the 4 labels after a
      Shift press; `f` copied `https://example.org/a_b?x=1` (trailing dot trimmed). LSan: the
      fontconfig suppression only. The owner's clipboard was empty before and was cleared again.
    - Stripped gcc release: 380,184 B.
    - Known limit: matches use absolute line numbers. When the history ring is full, new output
      while quick select is open can shift the labels by a line.
  - **P1c steps 1–2, row metadata + OSC 133 (nt-terminal wrote it in worktree
    `agent-a034f40c7fe9ebec8` from 9dd3854; the agent's session ended uncommitted. The lead
    reviewed it, applied the patch cleanly and integrated it):**
    - WRAPPED moved out of the cell into a per-row metadata word (cell bit 23 is now
      `AER_CELL_EXT`, reserved). History lines carry the word; `aer_sbline` stays 16 B
      (static assert).
    - OSC 133 A/B/C/D marks (D's status is clamped to 255); they are never answered.
      `aer_term_row_flags` and `aer_term_history_flags`. Marks follow reflow (OR merge; the last
      D wins). ED 2, RIS and scroll recycling clear them.
    - **Lead change (perf):** the agent permuted `meta` together with the row pointers, which
      regressed throughput by 1–2 %. `meta` is now indexed by physical row: `aer_row_meta` uses a
      multiply and shift instead of a divide (`rmul`; proof in internal.h, plus the exhaustive
      `test_row_index` over every cols × y ≤ 4096). Scroll does one lookup per row.
    - Lead integration: `gui.c` reads wrap through `abs_flags`, and search through the new
      `aer_search_src.flags`. Tests use the accessor; snapshot and invariant code that indexed by
      screen row was fixed.
    - **Pre-existing bug fixed:** in search, Return or Shift+Return past the oldest or newest match
      dropped the match and showed "No matches". It now wraps around (screenshot: `1 of 1` kept).
    - Evidence:
      - gate 6 builds 15/15, 0 warnings;
      - fuzz_term 92 s / 538,415 runs (agent version) and 92 s / 907,338 runs (final), both clean,
        seeded with OSC 133, region-scroll and alt-screen inputs;
      - ASan GUI: OSC 133 marks around a 2000-number soft-wrapped line, search across the wraps,
        two font steps (reflow); screenshots, no sanitizer reports.
      - Core A/B: `docs/benchmarks/p1c/README.md`. Final: ascii 0.982 (noisy CI); the other five
        workloads show no meaningful change. Accepted as the cost of the feature.
      - Stripped gcc release 384,280 B.
    - The worktree `agent-a034f40c7fe9ebec8` is integrated and can be removed with owner approval.
  - **P4d shell integration, prompt navigation and copy-last-output (lead, done):**
    - Keys: `previous-prompt` / `next-prompt` = ctrl+shift+Up/Down (the OSC 133 A row goes to the
      top of the view; past the last prompt, Down returns to the live screen). `copy-last-output`
      = ctrl+shift+g: selects and copies (clipboard and primary) the rows from the last finished
      command's C up to its D or the next A. A command still running is skipped; an empty output
      copies nothing.
    - `data/shell-integration/aer.{bash,zsh,fish}`, installed to `share/aer/shell-integration`
      (CMake and install.sh). Bash ≥ 4.4 uses PS0 plus PROMPT_COMMAND first and last (string or
      array form); zsh uses add-zsh-hook. Both add A/B to PS1 when missing and send OSC 7 with
      percent-encoding. Fish 4 emits 133 A/C/D itself, so its script sends only OSC 7; the fish < 4
      path is **untested** (no fish 3 here).
    - The child environment now has `TERM_PROGRAM=aer`; an inherited
      TERM_PROGRAM/TERM_PROGRAM_VERSION is dropped (pty test with an "outer" value). The scripts
      check it.
    - Evidence:
      - gate 6 builds 15/15, 0 warnings. The keymap test had used ctrl+shift+g as a free key; it
        now uses ctrl+shift+y.
      - Real interactive bash 5.3, zsh and fish 4.2.1 under a PTY: exact mark sequences (D;1 after
        `false`, `%20` in the cwd).
      - ASan GUI: copy-last-output gave `alpha\nbeta  gamma`, skipping a running command; prompt
        jumps Up×1 → `seq three`, Up×2 → `seq two`, Up×3 + Down → `seq two` (screenshots; one
        stale-frame run was discarded).
      - Scratch install/uninstall of the staged tree: the scripts are installed and removed.
        `package.sh` was not run (it deletes `build/dist`; the permission check refused).
    - **Incident:** the copy-last-output GUI test overwrote clipboard text the owner had copied
      after an earlier check showed it empty. It could not be restored. GUI tests now save the
      clipboard immediately before and restore it after.
    - Not done: automatic shell injection (as kitty and ghostty do); it is manual sourcing for now.
    - Stripped gcc release 388,376 B.
    - CBMC `sb_push` harness: edited by nt-terminal to the new signature, **not re-run**.
  - **SEC-P1P2 security review (nt-security, read-only, a5f09db..4143ca5):** no memory-safety
    defects; 2 medium, 3 low, 6 info. Lead fixes:
    - **M1 notification flood:** a per-pane token bucket (burst 3, then 1 per 5 s). Live: 20
      OSC 777 → 3 Notify calls (dbus-monitor).
    - **M2 body markup:** `&`, `<` and `>` are escaped as entities, never split at the cap
      (`aer_dbus_sanitize_markup`, test added). Live: `&lt;b&gt;x&lt;/b&gt; &amp; y` arrived
      escaped. On servers without markup support the entities may show literally; that is
      accepted (GNOME, KDE, dunst, mako and xfce all advertise body-markup).
    - **L1 notices:** primary-selection, text-input-v3 and xdg-activation were added to
      `notices.py`, and THIRD_PARTY_NOTICES.md was regenerated (additions only).
    - **L2 (partly):** a 5 s handshake deadline, checked on the next call. Still open: no
      automatic reconnect of the theme watch after the bus restarts.
    - **L3 split replies:** the whole 1 KiB reply queue is taken at once, so a dropped batch
      holds only whole replies.
    - **I1:** `process_rx` stops if a callback failed the connection, and the header contract now
      says "no aer_dbus calls from the callback".
    - **I3:** `ime_dup` is a strict UTF-8 filter (raw C1, overlongs, surrogates and > U+10FFFF
      dropped). A standalone ASan/UBSan check passes.
    - **Minor:** the preedit cursor is clamped.
    - **Open:**
      - I2: a test-hook comment;
      - I4: replies not checked against the sender (accepted: it needs the same UID);
      - I5: a seat-less activation might focus the window on non-GNOME compositors (verify on
        Sway/KDE: owner-blocked);
      - I6: fuzz the D-Bus state machine over a socketpair (nt-qa).
    - Evidence: gate 6 builds 15/15, 0 warnings (after a clang enum-float fix); fuzz_dbus 91 s /
      4.87 M runs clean.
  - **Next:** P1c-3 underlines and P1c-4 OSC 8 (threat review first); P3 graphics.
  - Stray build dirs `build/aer-*-gcc_*`/`*-clang_*` came from a mis-split loop. They are
    ignored; deleting them was declined by the permission check, so they are left.
- **Blocked on owner:** macOS hardware/Xcode/signing identity; HarfBuzz, XCB and FriBidi `-dev`
  headers (runtime libs present); KDE/Hyprland/Sway sessions; perf_event_paranoid; Frama-C;
  WezTerm; publishing.

- Previous goal: owner goal 2026-12-06 #2 "fastest and lightest fully capable native Linux terminal" (performance/verification loop; stretch targets are not stopping conditions). Previous goal "aer" phases A1–A4 landed; A5+ UI work continues later. Measurement rules changed 2026-12-06: see docs/performance/EXPERIMENTS.md (pin core benchmarks to cpu 2; startup on P-cores 0-5; launch_ns/stamp_ns harness).
- Architecture approval: given via owner goal 2026-12-05 (ADRs 0001–0005; local commits authorized)
- Base commits: 75faf58 (M0), 9d6d9be (interface), HEAD on `main` (see `git log`)
- Active agents/worktrees: none. Merged worktrees that can be removed with owner approval: agent-adf9ba02d5f0860fd (M1.1), agent-a00e1057b861c9a94 (QA), agent-a8ad4c085ea6a1e8e (reflow).

## v1.0 release preparation — IN PROGRESS 2026-12-06 (owner /goal "Prepare aer v1.0")
**Feature freeze** from 8e5c68c: only fixes, optimisation, verification, polish, packaging, docs.
Phases: R1 stability, R2 competitive gate, R3 final optimisation, R4 verification, R5 UI polish,
R6 packaging, R7 public docs, R8 readiness report and proposed tag. Publishing needs owner approval.
- **R0 (lead):** the 320 B LSan report in every GUI run comes from fontconfig 2.17.1 itself: a
  program that only calls `FcInit()` reports the same 320 B in 3 allocations. It is suppressed
  through `tests/lsan.supp` (documented). Tools unpacked into `build/scratch/comp/root` with
  `apt-get download` and `dpkg -x` (no system install; `. build/scratch/comp/root/env.sh`): foot
  1.25.0, Alacritty 0.16.1, st 0.9.3, Ghostty 1.3.0, xterm 407, vttest 2.7, CBMC 6.6.0, Z3
  4.13.3, htop, fish. zt rebuilt at 85f5b52 with Zig 0.17.0 (checksum verified).
  WezTerm is not in the archive; TildaZ still needs owner approval (installs GNOME extensions on
  first run); "cotty" still unresolved.
- **R4 CBMC proofs (lead, IN PROGRESS 2026-12-06, uncommitted):** CBMC 6.6.0 (scratch root), `proofs/cbmc/run.sh`, logs in `build/proofs/`.
  - PASS: `wcwidth` (all uint32 inputs), `sb_setup` (any budget), `parser_csi` (inductive step, ≤3 bytes, unwind 4;
    run without `--conversion-check`: its only 2 findings are the defined `(unsigned)(c - '0') <= 9u` wrap, log kept as
    `parser_csi_with_conversion_check.log`).
  - `sb_push`: needs a case split, 1 ≤ nmax ≤ 4 and 1 ≤ ccap ≤ 8, each case run with constant sizes (`-DSB_NMAX -DSB_CMAX`).
    It also needs the WLOG translation assumption: the oldest start is < ccap; the argument is in the harness.
    Symbolic sizes went OOM at 28 GB. An earlier "content copied" failure was a CBMC defect, not aer: the native
    replay of the counterexample is correct, and `proofs/cbmc/cbmc_memcpy_repro.c` is a 15-line repro.
    The 4×7 case was still running at handoff; run.sh does not loop over the cases yet.
  - `resp` (unwind 258) was still running at handoff (>30 min, ~5 GB); it may need a smaller formulation.
    `mark_intern` has not been run yet.
  - Still to do: finish the runs, add the case loop to run.sh, write `docs/verification/CBMC.md` (scope, bounds,
    assumptions, tool defect), update RESOURCE_MODEL.md, and commit.
- **Promo video (owner request, IN PROGRESS):** `tools/promo/` has `mp4enc.py` (system libx264 through ctypes plus its own MP4 muxer;
  tested, High profile), `capture.py` (records aer's own frames via `AER_SCREENSHOT` + `AER_DEBUG_KEYS`) and
  `headless.sh` (private headless gnome-shell with isolated XDG dirs, so no user extensions or dconf; the isolation is new
  and untested). Demo env: scratch `demo/` (clean HOME, prompt, colors/unicode/monitor/life, 17 MB big.txt).
  `apt-get download ffmpeg` was denied, so no ffmpeg is used.
  - **Done 2026-12-06 (uncommitted, outputs in ignored `build/promo/`):** `aer-trailer.mp4` (69 s, 1920×1080, 30 fps,
    H.264 High, faststart, 2070 frames, 59 MB), 11 composed + 6 raw screenshots, scene/compose sources in `build/promo/src/`.
    Fresh competitor run at 64c6bad (`build/promo/bench/`, run.sh = commands): cmd start median aer 3.2 ms, foot 24.5,
    zt 33.3, xterm 59.1, st 63.7, Alacritty 186, Ghostty 362, kitty 551 (10 rounds, each terminal's defaults); idle PSS
    excluding window buffers aer 4.0 MB, zt 5.4, xterm 7.2, st 7.4, foot 10.8, Alacritty 81.9, kitty 98.2, Ghostty 122.0;
    drain geomean (5 workloads, 5 runs, matched 100×30 monospace 11 pt) aer 201 ms, zt 233, Alacritty 332, kitty 422,
    Ghostty 480, st 509, foot 700, xterm 12 048. **zt still beats aer on ascii (258 vs 273) and unicode (241 vs 293).**
    foot scroll 19.5 s is an outlier worth rechecking. Playback not checked in a player (no H.264 decoder on this
    machine; container structure verified). Not published.
- **R6 packaging `dea465c`:**
  - `packaging/linux/package.sh` builds `build/dist/`: a portable tarball with manifest-based
    `install.sh`/`uninstall.sh` (per user `~/.local` by default), an `.deb` and `SHA256SUMS`.
  - Also added: generated `THIRD_PARTY_NOTICES.md` (Wayland protocol notices, Unicode License
    v3, run-time libraries), a **draft** proprietary `LICENSE` (owner must approve the final
    terms) and `aer --version`.
  - The tarball install/uninstall was tested in a scratch `HOME`: every installed file was
    removed and the config kept.
  - The binary needs glibc ≥ 2.38 (the `__isoc23_*` symbols come from the host's glibc headers).
    A build in an Ubuntu 22.04 container (glibc 2.35) was blocked by the permission check
    (docker run as root with host mounts). It needs owner approval.
- **R5 polish `6779a27`:** the Settings page broke at the default window width (~500 logical
  px): header buttons were clipped, labels were reduced to "D…" under a Reset link, the search
  placeholder was cut. It now has a responsive layout (compact nav, wrapping actions, stacked
  rows; one geometry function for drawing and hit-testing). A narrow-layout test was added.

## Phase B (premium native interface) — B1–B3 DONE 2026-12-06 (owner /goal)
- **B1 `e820b41`:** design system (`docs/design/DESIGN_SYSTEM.md`): the owner's exact palettes for
  both themes, metrics, states, materials and a surface-status table. The dark accent's ink is
  #101114 so text on #FF3038 meets AA (white is 3.7:1).
- **B2a `23dc402`:** the aer app icon in the title bar (generated header, `tools/gen_icon.py`).
- **B2 `6ed9e97`:** tab drag-reorder; move-tab keys (ctrl+shift+Page_Up/Down); tab context menu
  (new, move, close others, close); pane context menu on right-click (copy, paste, splits, zoom,
  close); keyboard menu (Menu / shift+F10, arrows, Return, Escape).
- **B3 `4456e90`:** Settings as an in-window tab (`src/app/settings_ui.c`, headless test
  `tests/app/test_settings_ui.c`). Pages: General, Appearance, Typography, Keybindings,
  Performance, Privacy, About. Search, validated live edits (comments preserved), chord
  validation, per-row reset, two-step Reset all, Reload, Open config file.
- **Evidence:** gcc/clang × debug/sanitize/release 13/13, 0 warnings.
  - ASan/UBSan GUI replays (drag, menus, Settings flows) are clean; LSan reports only the
    320 B fontconfig baseline.
  - Screenshots of both themes were checked.
  - Measurements are in `docs/benchmarks/v2/ui-b3-2026-12-06.md`: command start 2.92 → 2.98 ms
    (noise), idle PSS +44 kB, stripped binary 248.6 → 293.7 KB (+18 %; the Settings page is
    compiled `-Os`).
- **Not built (no fake controls):**
  - system appearance (needs a portal/D-Bus client);
  - settings import/export (no native file chooser);
  - profiles, workspaces, agents, local models, remote devices and compute (their subsystems do
    not exist yet; the design is in the doc);
  - a proportional interface font (planned B6, measure first).
- **Test-environment note:** Mutter throttles frame callbacks for test windows that are not
  visible, so screenshots of long scripted runs can show an earlier frame. Verify long runs
  through the config file or exit state instead.
- **B4:** focus mode: `ctrl+shift+Return`, a sidebar item or the pane menu hides the title bar and
  sidebar; the same key restores them, and the sidebar key or opening Settings also leaves it.
  Fixed: with server decorations, a Settings tab next to one terminal tab now shows the strip.
  Gate 13/13 × 6 builds, 0 warnings; ASan/UBSan replay clean (fontconfig baseline only).
- **B5 review (nt-qa, read-only):** no memory-safety defects (ASan/UBSan builds, 400k-operation
  random-event fuzz of the Settings model with and without a font, icon scaling n=1..144).
  Fixed:
  - **M1:** the release of a click that dismissed a menu fired the control underneath (it could
    close a tab or quit). That release is now dropped. Verified in the GUI: the window's Close
    button dismisses an open menu without quitting, and a second click quits.
  - **M2:** clicking away from a text field being edited lost the reload, or the validation error.
    The commit now forces a reload; an invalid value keeps the field open with its message.
  - **M3:** saving replaced a symlinked config with a regular file and forced mode 0600. It now
    writes through to the link's target and keeps the file's mode. The temporary file is created
    `O_EXCL|O_NOFOLLOW`.
  - **L1:** text fields accepted invalid UTF-8 and C1 controls; both are now dropped, and a
    sequence is never split at the cap.
  - **L2:** a tab drag stayed armed after a menu opened.
  - **Nit:** the About data (`/proc` read) is now read only when the page is drawn.

  Accepted as designed:
  - a layout change (pane exit, reload) closes an open menu;
  - global chords still work while editing a field;
  - ctrl+comma, Menu and shift+F10 are taken from applications (all rebindable, or set to "none").

  Tests added: commit-on-leave, invalid-keeps-open, C1/invalid-UTF-8 paste, symlink and mode
  preservation. Gate 13/13 × 6 builds, 0 warnings; ASan/UBSan GUI replay clean.
- **Next:** resume the E19b agent (ascii history) after the rate-limit reset. Later: B6, a
  proportional interface font (measure first); system appearance (portal client).

## Phase A7 (menu sidebar, splits, tiling) — DONE 2026-12-06 (owner request)
- **Sidebar:**
  - Toggled with the ≡ title-bar button or `ctrl+shift+m`. Docked on the left; the panes reflow beside it.
  - Shows tabs (click to switch, pane-count badge, Swiss-red active indicator, new tab), pane actions (split right, split down, auto-tile split, zoom/unzoom, close) and tiling presets (columns, rows, grid, main + stack, balance).
  - Key hints are shown when they fit. One item table drives drawing and hit-testing. It is redrawn only with the title bar's damage, allocates nothing, and does no work while closed.
- **Tiling:** `aer_layout_arrange` (COLUMNS/ROWS/GRID/MAIN) rebuilds the tree over the same panes, keeping focus. `aer_layout_split_auto` splits along the focused pane's longer side. New keys:
  - `split-auto` alt+shift+Return;
  - `next-layout` alt+shift+space (cycles the presets);
  - `toggle-sidebar` ctrl+shift+m.
- **Tests:** layout exact-cover tests for 1–9 panes × 4 presets (disjoint, inside the area, areas sum to the area, serializable, focus kept), shape tests, auto-split direction and capacity.
- **GUI replay:** screenshots of the sidebar, three auto-splits, the Grid click and the close all checked. ASan/UBSan GUI replay (gcc and clang): sidebar clicks, presets, auto-splits, closing all panes. No ASan/UBSan errors; LSan reports only 320 B inside fontconfig/expat config parsing (library-internal).
- **Gate:** gcc/clang × 3 modes 12/12, 0 warnings. Stripped binary 248 632 B (+8.2 KB).
- **Not yet:** keyboard navigation inside the sidebar, drag-reordering tabs, a settings entry, persisting sidebar state.

## Phase A6b (rename back to aer) — DONE 2026-12-06 (owner request)
- **A6 reverted.** The product name is **aer** again: binary `aer`, `aer_`/`AER_`, `include/aer/`, `dev.aer.terminal`, `tools/aer-check.sh`, `AER_*` debug env.
- **Code:** identical to 4748095 (pre-A6) except the config fallback, which is now `aer/aer.conf`, else `air/air.conf`, else `nt/nt.conf` (tested).
- **Gate:** gcc/clang × 3 modes, 12/12, 0 warnings.
- **Install:** the `air` binary, launcher entry, icons and Desktop shortcut were removed. Installed `~/.local/bin/aer`, `dev.aer.terminal.desktop` (absolute Exec), icons and a trusted `~/Desktop/aer.desktop`. Launch verified with a screenshot.
- **Logs:** EXPERIMENTS entries E17/E18 and probes P1–P6 were written during A6 and use `air_*` identifiers; they stay as recorded. They correspond to the `aer_*` functions.
- **Logos:** the wordmark `logos/aer.png` matches the name again.

## Phase A6 (rename aer to air) — DONE 2026-12-06 (owner request)
- **Renamed:**
  - binary `air`; C prefixes `air_`/`AIR_`; `include/air/`; app_id/icon `dev.air.terminal`;
  - `tools/air-check.sh` and `tools/air-env.sh`; build dirs `build/air-*`;
  - debug env `AIR_SCREENSHOT`, `AIR_TRACE_STARTUP`, `AIR_BENCH_NOWAIT`, `AIR_DEBUG_KEYS`; terminfo entry `air`;
  - project skills' commands and live ADR text.
- **Not renamed:** historical evidence (EXPERIMENTS, benchmarks, reviews, reports, earlier STATUS sections) keeps the names it was recorded with. The `nt-*` agents and skills are unchanged.
- **Config compatibility:** `air/air.conf`, else an existing `aer/aer.conf`, else `nt/nt.conf` (test_legacy_path extended).
- **Logos:** the app icon (`logos/app_icon.png`, frosted "a") is name-neutral and already ships as the `dev.air.terminal` hicolor icons. **The wordmark `logos/aer.png` still spells "aer." and needs a new "air." asset from the owner.**
- **Installed for the owner** (no sudo): `cmake --install build/air-release-gcc --prefix ~/.local --strip`, giving `~/.local/bin/air` (240 KB), the launcher entry `~/.local/share/applications/dev.air.terminal.desktop` (Exec set to the absolute path), the hicolor icons, and a trusted Desktop shortcut `~/Desktop/air.desktop`.
- **Gate:** gcc/clang × debug/sanitize/release 12/12, 0 warnings. The installed binary launches and was screenshot-verified.
- **Worktrees:** the four merged agent worktrees were removed with owner approval; each was verified merged or superseded first.

## Phase A3 (terminal protocols) — IN PROGRESS 2026-12-06
- **Done in 2a698d4:**
  - mouse tracking 9/1000/1002/1003 (one at a time), SGR 1006 and SGR-pixels 1016 encodings, legacy X10 bytes limited to cell 222. Shift bypasses tracking so local selection still works.
  - wheel reports as buttons 4/5; focus events 1004; alt-scroll 1007 (on by default, so the alt-screen wheel can be turned off).
  - synchronized output 2026: presentation is held while the mode is set, capped at 150 ms by a lazily created one-shot timerfd.
  - DECRQM answers all of these.
- **Tests:** `aer_mouse_encode` exact bytes for every mode and encoding, plus an exhaustive cap/bounds sweep (`tests/app/test_input.c`). Mode exclusivity, DECRQM and RIS in `tests/core/test_core.c`.
- **Not verified:** GUI mouse reporting in vim/htop/tmux needs the owner (no input injection on GNOME). Add this to the owner interactive check.
- **de9cd36 OSC 52:** clipboard write only (read requests are never answered), strict base64, a heap buffer for OSC 52 only (at most 4 MiB, freed at the terminator or on CAN), and the `terminal.clipboard-write = allow|deny` setting.
  - Verified with unit tests, fuzz_term (91 s, 539k runs, clean) and a live Wayland round trip under ASan: allow sets the clipboard, deny leaves it unchanged. The owner's clipboard was restored afterwards.
- **dff51d2 terminfo:** `data/terminfo/aer.terminfo` is built with tic and installed under share/terminfo. CTest `terminfo` feeds every non-key string capability to the core: 93 checked, 0 unsupported.
  - The probe found 13 mismatches in the inherited xterm-256color entry. Fixed by implementing DECSTR, ?12, the ?3/?4 reset no-ops and XTVERSION, and by cancelling rep and the title-stack parts of smcup/rmcup. QA's reply allowlist was updated for XTVERSION and DECRQM state 4.
  - The default TERM stays xterm-256color, because ssh hosts lack the aer entry.
- **529de00 search (Ctrl+Shift+F):**
  - Searches logical lines across soft wraps, skips wide-char padding, uses smart case (Latin-1, Greek, Cyrillic) and counts overlapping matches as "n of N".
  - The current match becomes the selection, drawn with a new `match` token plus an accent underline. Contrast is enforced by tests.
  - `AER_DEBUG_KEYS` replays keys for UI screenshots (debug aid, off by default).
  - Screenshots in dark and light; ASan GUI runs over all key paths.
- **331ab4c A4 configurable shortcuts:** a `[keybindings]` section with type `AER_CFG_KEYS`. The defaults equal the previous fixed keys. Unknown key names and conflicts are reported, and the keymap is rebuilt live on reload. Tests: test_keymap, config syntax, fuzz_config (31 s, 3.3M runs).
- **454125f:** an intermittent pty test assertion fixed (a zero-length write may let the flush drain bytes).
- **Binary growth (never hidden):** stripped gcc Release went from 187,192 B at A1 to 207,672 B at 529de00 (`.text` +20.8 KB):
  - async clipboard and input queue: +5.2 KB;
  - mouse, focus and sync: +3.3 KB;
  - OSC 52 and terminfo: +1.4 KB;
  - search: +10.9 KB, mostly -O3 inlining of cold UI code into render_frame and on_key.
  - The 183,000 B baseline was measured with clang. Candidate E9: `cold`/-Os for UI-only paths (measure first).
- **Reflow (merge a9dfd52, integration a6f4e64):** done by nt-terminal in worktree `agent-a8ad4c085ea6a1e8e`, then reviewed and merged by the lead.
  - **Algorithm:** two streaming passes over logical lines spanning scrollback and screen, in O(old cells + new rows).
  - **Atomic:** all allocations happen before the commit point, and the alloc-fail hook is tested at every allocation.
  - **Anchoring:**
    - the cursor's line keeps its position;
    - growing pulls history back;
    - the alternate screen is not reflowed, while the primary underneath is.
  - **test_reflow:** round trips, wide-char padding, marks and SGR, DECSC, a property test with 1350 resizes, a chaos test, and a 1M-cell line.
  - **Lead changes:** test_core expectations (pull-back), a defensive clamp on history pull, and a GUI clamp of the scrollback view after reflow.
  - **Bench:** an 8 MiB scrollback reflows in 4.4–5.6 ms (200 to 80 columns) and 3.7 ms (80 to 200), per the agent's measurement.
  - **Core A/B** (`docs/benchmarks/a3/core-reflow-ab.txt`, 7 interleaved runs): throughput ratio 0.98–1.04, within spread.
  - **Binary:** stripped 207,672 B to 219,960 B (+12.3 KB).
  - **Known limits:**
    - a DECSC cursor that scrolled into history is clamped to the top row;
    - content below the cursor that does not fit is dropped (as before);
    - a wide char at width 1 degrades to narrow;
    - resize briefly reserves a second scrollback arena (virtual, up to the budget).
  - **Not verified:** reflow while dragging the window interactively (owner check).
- **Remaining for A3:** OSC 8 hyperlinks and OSC 133 prompt marks (both need per-row or per-cell metadata in the grid). OSC 7 is done (A4 follow-up).
- **A4 panes/splits/tabs:** landed (see Phase A4 below).

## Performance goal #2 — IN PROGRESS 2026-12-06 (log: docs/performance/EXPERIMENTS.md, raw: docs/benchmarks/v2/)
- **Measurement corrections (affect all earlier numbers):**
  - Core throughput is bimodal on this hybrid CPU: P-core ~350–430 MiB/s ascii, E-core ~120, LP-E ~64. Use `tools/bench/ab.py --cpu 2` (added); never compare absolute numbers across sessions, because the platform power state drifts (the same binary measured 430 and then 195 MiB/s).
  - The first-frame timestamp included Compose loading (2.5–6 ms); it is fixed and now excluded.
  - "Command startup 11.6 ms" was mostly harness overhead (`date`). New harness `tools/bench/src/{launch_ns,stamp_ns}.c`.
  - Pinning a startup benchmark to one CPU makes aer and its shell share that core; use P-cores 0-5.
- **Accepted:**

  | Exp | Change | Result |
  |---|---|---|
  | E10 | UTF-8 text run | unicode +14.5 % [1.141, 1.152], mixed +9.7 %, no regressions |
  | E12 | MAP_POPULATE shm | configure→frame-sent 5.00→4.23 ms [0.829, 0.885] |
  | E13 | lazy bold/italic faces | idle PSS −667 kB |
  | E14 | malloc_trim after startup | −68 kB |
  | E16 | 12-byte cell behind accessors (owner-approved; ADR-0003 amended 56c1f91; commit 59d2a29) | ascii +7.4 % [1.067, 1.083], holdout +7.2 % [1.064, 1.080], others +1 to +3 %, no regressions; history 4/3 lines per MiB; render pixel-identical |

- **Rejected and reverted:**
  - E11: text-run locals, −1 %.
  - E15: zero-extent row clear, −2 to −8.5 %; refutes the architect's row-clear bandwidth estimate.
- **Current figures, with the honest harness:**
  - Command start median **2.97 ms**; kitty 0.45.0: 738 ms.
  - First frame sent: 8.8–10.6 ms best, 20–24 ms median; it depends on when the compositor sends configure (4.7–17 ms after main).
  - Idle PSS **4.49 MiB**: shm window buffer 1.9 MiB (inherent to CPU rendering at 1265×764, shared with the compositor), heap ~1 MiB, libraries ~0.6 MiB.
  - Pinned throughput, today's power state:

    | Workload | MiB/s | Target |
    |---|---|---|
    | ascii | ~195 (≤430 boosted) | 500 |
    | unicode | ~103 | 250 |
    | sgr | ~189 | 350 |

  - Stripped binary (gcc): 236 KB.
- **Cell layout:** done (E16). Remaining architect steps: row metadata (`aer_row` flags) together with OSC 133; WRAPPED moves to row flags; OSC 8 as per-row ranges (needs a threat review).
- **Competitors 2026-12-06** (`docs/benchmarks/v2/competitors-2026-12-06.md`; zt v0.11.0 and TildaZ d7227011 built from source with Zig 0.17.0 in the scratchpad):
  - aer: command start 2.90 ms, idle PSS 4.44 MiB.
  - zt: 33.4 ms, 8.6 MiB.
  - kitty: 748 ms, 69.5 MiB.
  - In-window drain: aer wins sgr, scroll and mixed. **zt wins ascii (aer 1.19× slower) and unicode (1.06×)**, with unmatched geometry (zt 80×24, bitmap font).
  - aer's drain is dominated by the pump (read + parse, 167–200 of ~240 ms); about 2 900 reads of ~5.9 KiB each.
  - TildaZ was not run: its first launch installs GNOME Shell extensions and autostart entries, so it needs owner approval.
  - "cotty" is unresolved: the GitHub projects of that name are shared/agent PTY tools, not GUI emulators.
- **Blocked by owner actions:**
  - perf (`sudo sysctl kernel.perf_event_paranoid=1`) for cycle-level profiling.
  - Competitors: need foot, alacritty, stterm, wezterm, ghostty (packages, or approval to build from source); the TildaZ run needs approval for its desktop-integration side effects; the cotty project needs identifying.
  - Formal tools: frama-c (opam), cbmc, z3, cvc5, why3 are absent.
  - The CPU platform profile is "balanced"; benchmarks on "performance" would be less noisy (root needed).
- **Next unblocked work:**
  0. In-window ascii drain vs zt. Findings (EXPERIMENTS: E17, E18, probes P1–P6):
     - air and zt make the same number of reads (~25 k) and spend the same system time; zt uses ~30–40 ms less user time.
     - air's ascii time is ~45 % history push, and it is bound by history write traffic: 1 MiB budget +9 %, 64 MiB budget −40 %.
     - E17 (SSE2 scan) and E18 (SSE2 trim) were rejected.
     - **Proposal awaiting owner approval:** compact plain-text history lines (ADR-0003 change). Also pending: a geometry option for matched comparisons.
  1. Reserve the window buffer's pages during the compositor wait from a cached last device size (~2.5 ms of first frame).
  2. Lazy fontconfig teardown, measured against first-fallback-glyph latency.
  3. Exhaustive/model tests for `aer_grid_print_text` UTF-8 validity, as a proof stand-in until CBMC is available.
  4. Input-latency instrumentation review.

## Phase A4 (panes, splits, tabs) — IN PROGRESS 2026-12-06
- **Done (gui.c refactor, lead, serial):**
  - **Panes:** `pane` struct owning a session, row damage, selection, scroll view and mouse state. Each tab is an `aer_layout` tree; up to 32 panes in total (the epoll fd table holds 64).
  - **Splits and tabs:** split right/down, focus by direction, zoom and close.
    - New panes and tabs start in the focused pane's cwd (`/proc/<fg pgrp>/cwd`).
    - A pane whose shell exits closes; the window quits after the last one, returning the exit status of the last pane to exit (`-e` behaviour kept).
    - Children of panes closed by the user are reaped on SIGCHLD (verified: no zombies after closing 3 of 4).
  - **Tab strip in the CSD title bar:** tabs with a Swiss-red active indicator, hover, close ×, pane-count badge and ellipsis titles, plus a + button.
    - Mouse: middle-click closes a tab with all its panes; empty space drags or double-click maximizes.
    - With SSD the strip shows only when there is more than one tab.
  - **Split rendering:** 1 px border gaps; the focused pane of a split gets a 2 px accent rule; the window title follows the focused pane.
  - **Per-pane features:** search, mouse reporting, focus events (sent on pane switch too), OSC 52 and sync output (any visible pane).
  - **Keybindings (configurable):**

    | Action | Default |
    |---|---|
    | new-tab | ctrl+shift+t |
    | close | ctrl+shift+w |
    | next-tab | ctrl+Tab / ctrl+Page_Down |
    | previous-tab | ctrl+shift+Tab / ctrl+Page_Up |
    | split-right | alt+shift+plus |
    | split-down | alt+shift+minus |
    | focus-left/right/up/down | alt+arrows |
    | zoom-pane | ctrl+shift+z |

  - **Build:** Release now compiles with `-ffunction-sections -fdata-sections` (the existing `--gc-sections` was inert without them); the cold layout library is built `-Os`.
- **Evidence:**
  - Gate: gcc/clang × debug/sanitize/release, 12/12 suites, 0 warnings. ASan GUI runs (split/tab/focus/zoom/close/search) were clean.
  - Screenshots: scratchpad `shots/split-{dark,light}.png`, `focus.png`, `zoom.png`, `search-dark-crop.png`.
  - Startup A/B vs aab3e7c, clang Release, 3 interleaved rounds × 5 (`docs/benchmarks/a4/startup/`):

    | Measure | Base (median) | A4 (median) |
    |---|---|---|
    | Shell ready | 12.71 ms | 12.08 ms |
    | First frame | 27.52 ms | 24.72 ms |
    | Idle PSS | 5,182–5,196 KB | 5,222–5,256 KB |

    Ready and first frame are within spread. Idle PSS is +40–70 KB (+1%); it is a regression, not hidden. On today's machine state the base also measures 5.1 MiB, above the 4.7 MiB baseline recorded earlier.
  - Stripped binary, gcc (`docs/benchmarks/a4/size.txt`):
    - base 219,960 B; base with function-sections 215,864 B; A4 236,344 B.
    - Tabs/splits cost **+20.5 KB at equal flags**.
    - Before the section/-Os fix A4 was 265,016 B, mostly unused layout save/load plus `aer_layout_balance` inlined to 11 KB.
  - Core A/B with sections vs without (`docs/benchmarks/a4/core-sections-ab.txt`): neutral, 0.98–1.00. The ascii workload is bimodal from CPU boost (~340 vs ~160 MiB/s); a re-run with alternating order gave 162.5 vs 158.2.
- **Known limits:**
  - Hidden tabs are resized when shown, not while hidden.
  - No pane resize by keyboard or drag yet; no tab rename, reorder or context menu (A5).
  - Reflow of cursor-positioned output (e.g. fastfetch) in a narrowed pane looks clipped; expected for absolute-positioned output.
- **Not verified:** real-compositor mouse interaction with tabs and splits (owner check; the screenshots used key replay).
- **Independent review of 5f29911** (feature-dev:code-reviewer): no critical or high findings; all four were fixed in the follow-up commit.
  - Medium: a release in the bar after a press in a pane left `ptr_pane`/selection stuck and could fire bar buttons; it now finishes in the pane.
  - Low: the exit status could come from an earlier pane; a user close now returns 0, and the status is the last removed pane's.
  - Low: the tab × (and a middle-click) now closes the whole tab.
  - Low: the split failure path now deletes its loop slot.
- **OSC 7 (A3 item), same commit:**
  - Core stores the percent-decoded `file://host/path`, strictly validated (scheme, absolute, no NUL/C0/DEL, ≤1024 B, bad escapes rejected). API: `aer_term_cwd(t, &host)`.
  - New panes and tabs prefer it when the host is empty, localhost or gethostname and it is an existing directory; otherwise `/proc/<pgrp>/cwd`.
  - Tests: test_osc7 (positive, 8 negatives, overlong). fuzz_term 60 s, 469k runs, clean. Live check: a new tab opened in `/usr/share` reported by OSC 7.
- **OSC 133 deferred:** prompt marks need row-level metadata in the grid (a column-0 cell flag is overwritten by the prompt text). This is scoped as a core task for nt-terminal.
- **Next:**
  1. Done: keyboard resize (alt+shift+arrows, 5% steps, clamped 5–95%) and balance (ctrl+shift+b); screenshot `shots/resize-balance.png`.
  2. Done: divider drag with the mouse.
     - Layout API `aer_layout_divider_at` (±3 px slop, outer wins at junctions) and `aer_layout_drag`, with a resize cursor. Test: test_divider_drag.
     - `AER_DEBUG_KEYS` now replays pointer events (`mv:`, `dn:`, `up:`, `mid:` X,Y in **logical** px; display scale is 1.25 here).
     - Verified by replay (`shots/ptr.png`): divider dragged to x=300; middle-click closed a tab; a selection released on the window close button did not quit (review fix 1).
  3. Next: A5 frame: profile dropdown, menu, settings button, tab rename/reorder, context menus.

## Phase A2 (stability fixes) — DONE 2026-12-06
- **5b8521a** (F9, F10): spawn plans envp, PATH and argv before fork; the child is async-signal-safe; close fallback bounded by RLIMIT_NOFILE.
- **5d94261** (F1 residual, F8, F11): asynchronous clipboard send (refcounted snapshot, at most 4 transfers, 5 s deadline); paste receive deadline; ordered streaming input queue in `aer_session` (32 MiB bound) used by the GUI and headless.
- **Independent review (nt-security):** accept with changes.
  - Fixed in 8afab3e, with negative tests:
    - M1: a bare command not found on PATH ran `./name` from the cwd; it now exits 127.
    - L1: directory candidates on PATH are skipped.
    - L3: geometric queue growth.
    - I1: signal dispositions are reset before unmasking.
  - Documented: L2 (no `/bin/sh` fallback for shebang-less scripts).
  - Accepted as DoS bounds:
    - L4: a send deadline is absolute, so a slow receiver of a very large copy is cut off after 5 s.
    - L5: a fifth concurrent receiver gets EOF.
  - Open:
    - I2: use `getpwuid_r` before threads exist in M2.
    - I3: the close fallback misses fds above a lowered rlimit. close_range needs glibc 2.34 or later.
    - The clipboard deadlines need a compositor, so they are manual or native checks only.
- **Gate at 2a698d4:** gcc and clang × debug, sanitize and release, 8/8 suites, 0 warnings. New suite `session`: 1 MiB paste streamed and ordered before typed keys; 32 MiB bound.

## Phase A1 (rename nt to aer) — DONE 2026-12-06
- **Renamed:** binary `aer`; C prefixes `aer_`/`AER_`; `include/aer/`; app_id `dev.aer.terminal`; `tools/aer-check.sh` and `tools/aer-env.sh`; build dirs `build/aer-*`; debug env `AER_SCREENSHOT`, `AER_TRACE_STARTUP`, `AER_BENCH_NOWAIT`.
- **Not renamed:** project agent and skill names (`nt-*`), because CLAUDE.md references them. Historical evidence (benchmarks, reviews, EXPERIMENTS) keeps its recorded names.
- **Config compatibility:** `$XDG_CONFIG_HOME/aer/aer.conf`; if it does not exist, an existing `nt/nt.conf` is used and edited in place. Covered by `test_legacy_path`.
- **Brand:** palette derived from `logos/`. Dark theme: graphite surfaces, silver/frosted-white text. Light theme: frosted-white surfaces, graphite ink. Swiss red is the accent only.
  - Tests enforce AA text contrast, plus 3:1 for the accent and focus ring.
  - Icons: hicolor 16–512 px. Desktop entry `data/dev.aer.terminal.desktop`. Install rules added; staged install is 624 KB, mostly icons.
- **Gate:** gcc/clang × debug/sanitize/release, 7/7 suites, 0 warnings. fuzz_term 30 s/162 k runs and fuzz_config 20 s/5.4 M runs clean (new `build/aer-fuzz`).
- **Baselines** (same session, 10 runs each):
  - First frame p50 19.3 ms (baseline 23.1).
  - Command start p50 11.9 ms (baseline 11.6; within spread).
  - Stripped binary 183,000 B (unchanged).
  - **Idle PSS:** today about 5.10 MiB for aer, but the baseline commit 24fef90 measures 5.16 MiB on today's desktop. So 4.7 MiB was environment-dependent, not a code regression. **USS (private memory, environment-independent) is now tracked: aer 2,640 kB vs 24fef90 2,636 kB.** PSS is reported against same-session builds only.

## Task M1.4/independent-review (2026-12-06) — DONE except owner interactive check
- Objective: independent review of untrusted-input paths for the M1 gate: PTY lifecycle (`src/pty`), VT parser/dispatch/grid (`src/core`), clipboard + paste + key input (`src/platform/linux/wayland/wayland.c`, `src/app/gui.c`, `src/app/input*`).
- Base: c71748a. Reviewers: nt-security (read-only, threat/security review → `docs/security/REVIEW-M1.md` written by lead from its report); nt-qa (writer, worktree, new negative/regression tests only under `tests/` + `fuzz/`; no `src/` edits; findings reported, fixes done by lead).
- Acceptance: findings with severity/file:line/evidence; nt-qa tests pass or fail with documented defects under gcc/clang debug + ASan/UBSan (`tools/aer-check.sh`, `CC=clang tools/aer-check.sh sanitize`); no unexecuted test reported as passed.
- Stop: any change needing `src/`, root CMake or public header edits is returned as a proposal.
- Results:
  - **Security** (nt-security): no Critical or High findings; 1 Medium (F1), 7 Low, 4 Info. `docs/security/REVIEW-M1.md`.
    - Fixes F1–F8: 460e31a. Re-review verdict "accept with changes"; changes applied in 6325407.
    - Open, M2: F1 residual (the 500 ms bound is per receive request; make the send async), F8 timer, F9 (exec after fork), F10, F11.
  - **QA** (nt-qa, worktree branch `worktree-agent-a00e1057b861c9a94`, f5279b9, cherry-picked as 2180f0a): hostile tests for core (CSI sweep of about 79k sequences, OSC/DCS bounds, split differential, random resize), PTY (queue bound, rlimit spawn failure, fd leaks, signal state) and input (paste property, about 900k key combinations), plus fuzz wide-pair invariants.
    - Found K1 (ALM not stripped from titles), K2 (stale pending wrap restored after a widen) and K3 (Alt key encoding not all-or-nothing), all Low. All fixed in a46545c, together with paste CRLF→CR.
  - **Gate on a46545c:** gcc/clang × debug/sanitize/release all 7 suites pass, 0 warnings. test_core: 7,413,343 checks.
    - fuzz_term: 60 s, 337 k runs clean with the new invariants. ASan GUI smoke run clean.
    - headless F4/F5 checked by running them (no CPU spin; SIGTERM with a HUP-ignoring child gives rc 143 in 1.04 s).
  - **Remaining for the M1 gate:** the owner's interactive check (typing, vim/htop, resize, selection+copy/paste, a clipboard paste to another app with more than 64 KiB, drag over the window then paste, scroll, close button).

## Done and verified (2026-12-05)
| Area | What | Evidence |
|---|---|---|
| M1.1 core | `nt_core`: resumable VT parser (ADR-0002 scope), UTF-8 decoder, grid w/ row ring, alt screen, scroll regions, wide chars, byte-budgeted scrollback, response allowlist, OSC title sanitization, DEC special graphics (G0/G1, SO/SI) | `test_core` 770 checks; split-at-every-byte equivalence; `fuzz_term` 60 s / 1.33 M runs clean (worker run) |
| M1.2 pty/headless | `nt_pty` (posix_openpt, setsid, CLOEXEC, close_range of inherited fds, bounded write queue), epoll loop, `nt --headless` | `test_pty` 7 lifecycle tests (exit status, env/size, resize, 200 KiB write w/ EAGAIN, fd hygiene, SIGHUP on close, exec failure); `headless_echo` integration |
| Config | Schema-driven settings (X-macro), validation, reset, comment-preserving atomic save | `test_config`; `fuzz_config` 60 s / 4.87 M runs clean |
| Render | CPU primitives, row renderer (runs, inverse, dim, underline/strike, cursor styles, spans, opacity), procedural box drawing/blocks, dark/light tokens | `test_render` incl. WCAG contrast assertions |
| M1.3 GUI | Wayland window (xdg-shell, wl_shm, fractional scale, SSD/CSD, xkb compose/repeat, cursor-shape, clipboard), fontconfig/FreeType glyph cache w/ fallback + colour emoji, damage-driven rendering, scrollback view, selection/copy/paste, live config reload | screenshot `docs/screenshots/m1-default-dark.png` (frame dump, GNOME 50 @1.25); GUI run under ASan/UBSan clean; `test_input` key encoding |
| Layout | Pane tree: split, close, directional focus/swap, resize, zoom, balance, text serialization | `test_layout` |

Gate (`tools/aer-check.sh`, all 6 suites): gcc 15.2 debug ✔, clang 21.1 debug ✔, gcc ASan/UBSan ✔, clang ASan/UBSan ✔, release gcc/clang build ✔; zero warnings with project warning set.

## Benchmarks (governor powersave; raw files in docs/benchmarks/)
- Core parse throughput (Release, 120×40, 8 MiB scrollback, 64 MiB workload): gcc 188–199 MiB/s, clang 202–207 MiB/s — `m1/core-throughput.txt`
- End-to-end headless `nt --headless -- cat W`: 582 ± 65 ms (~110 MiB/s) vs raw PTY relay 394 ± 18 ms — `m1/headless-e2e.json`. Single-threaded parse is serialized after reads; candidate M3 work, not yet profiled (perf blocked, see below).
- Headless peak RSS 7.6 MiB (4 MiB scrollback budget filled). Binary 62 KiB, stripped 54 KiB, deps: libc only.
- GUI startup / idle PSS vs kitty, GNOME Terminal, Ptyxis: `docs/benchmarks/m1/RESULTS.md`. nt first frame p50 49.4 ms (target <10 ms NOT met); idle PSS 6.6 MiB total, ≈2.9 MiB core excl. window buffers. Competitors 32–84 MiB.
- Not measured yet: input latency, idle CPU/wakeups, matched-feature throughput in-window, foot/Alacritty/Ghostty/st (not installed).

## M3 progress (2026-12-05, lead, serial work, no worktrees)
Method: benchmark suite v1 (`docs/performance/SUITE.md`), interleaved A/B with bootstrap CI +
Holm (`tools/bench/ab.py`, `startup_ab.py`), log `docs/performance/EXPERIMENTS.md`, competitive DB
`docs/performance/COMPETITIVE.md`, raw data `docs/benchmarks/m3/`.
| Exp | Change | Result | Commit |
|---|---|---|---|
| E1 | O(1) two-stage wcwidth table (exhaustively equivalent) | unicode +21.9 %, mixed +12.6 % | d25b571 |
| E2 | word-wise trailing-blank trim on scrollback push | ascii +11.8 % | d25b571 |
| E3 | SSE2 printable-run scan | +3.7 % n.s. → rejected, reverted | — |
| E4 | startup: font discovery overlaps compositor configure; lazy Compose; resize w/o re-match | first frame 45.2 → 29.7 ms | c78321f |
| E5 | font match cache + background fontconfig re-validation (self-healing, TSan clean) | 29.7 → 18.7 ms (cum. −59 %) | 832dd73 |
| C1 | in-window drain vs kitty 0.45 (32 MiB ×4 workloads) | nt time 0.55–0.58× kitty, all CIs < 1 | 34daf56 |
| — | idle CPU/wakeups nt vs kitty | both 0 / 0 (tie) | (m3/idle.txt) |
| E6 | circular scrollback arena (exact memory bound, model-tested + mutation-tested) | ascii +22.1 %, holdout +20.5 %; adversarial RSS 12.1 → 6.4 MiB | (see log) |
| F1 | combining marks (interned table, rendered/copied/dumped) | no detected regression; matched unicode drain vs kitty 0.506× [0.473, 0.538] | ef880a0 |
| C2 | startup/PSS re-run | nt first frame p50 23.1 ms vs ≥144 ms others; idle PSS 4.7 MiB (target <5 MiB met) vs 26–78 MiB | 24fef90 |
| — | bench_render: warm full frame 0.27–0.30 ms (P-core 0.32, E 0.46, LP-E 1.53 ms); cold unicode cost = glyph rasterisation | | c55b8ba..12058b0 |
| R1 | independent nt-security review of M3 changes: 1 High (copy overflow), 1 Medium (mark-hash DoS), 4 Low — all fixed except L5/I4 (info) | `docs/security/REVIEW-M3.md` | 184fb86 |
Findings: in-process parse ≈ 270 MiB/s steady state, short runs page-fault/frequency bound;
in-window 88–126 MiB/s (pump ≈ 85 %, render ≈ 15 % of nt CPU time). Formal verification not
started: tools absent (blocker 5).

## Open blockers
1. GUI deps installed by owner 2026-12-05 (resolved). Later (M2 X11/shaping): `libharfbuzz-dev libxcb1-dev libxkbcommon-x11-dev libxcb-shm0-dev`. Optional: `lua5.4 liblua5.4-dev` (plugins), `libqrencode-dev` (QR; or we implement QR encoding ourselves), `foot alacritty xterm vttest` (comparisons/conformance).
   No input-injection tool (ydotool/wtype) or compositor screenshot API usable on GNOME: interactive checks need the owner; visual checks use AER_SCREENSHOT frame dumps.
2. `kernel.perf_event_paranoid=4` blocks `perf`; owner may set `sudo sysctl kernel.perf_event_paranoid=1` for M3 profiling.
3. `~/.local/bin/ollama` is not a working binary (prints "Not: not found"; likely a failed download). Local-AI verification (M7) needs a working Ollama or llama.cpp install by the owner. Not touched.
4. Agent CLIs: only Claude Code 2.1.337 installed; OpenCode/Codex/Gemini CLI absent (adapters can be built, verified only against Claude Code + fixtures).
5. Formal verification tools absent: no frama-c, cbmc, z3, alt-ergo (and no opam/pip). Needs owner install, e.g. `sudo apt install frama-c-base cbmc z3 alt-ergo` (package names to confirm). Until then no proof is claimed; invariants are checked by exhaustive/differential/property tests only.
6. Competitors foot, Alacritty, Ghostty, st, WezTerm, zt not installed and not buildable without packages (meson, cargo, zig, pixman, X11/Xft, EGL dev). Owner may `sudo apt install foot alacritty xterm` (+ others) for the competitive gate; until then only kitty/GNOME Terminal/Ptyxis comparisons exist.
7. CPU governor is `powersave` and cannot be changed without sudo; A/B ratios are used for decisions, absolute numbers are conservative.

## Known gaps / risks
Combining marks stored/rendered without shaping (stacked marks overlap, Mc not reordered, ZWJ not joined); no reflow on resize (A3); OSC 8/52/7/133 unsupported yet (A3); mouse/2026 GUI behaviour unverified interactively; DECRQM answers 0 for unknown modes (spec-compliant); double-line box corners approximate; licence table in ADR-0005 unverified; nt_term_new at max 4096² allocates 2×256 MiB (bounded but large).

## Next actions (M3, resume here)
0. Done 2026-12-06: E7 fuzzed (91 s, 757 k runs, CSI seeds, clean); review L5/I4 fixed. Owner: typing run for key->commit latency (EXPERIMENTS). Next: input latency method (key → commit, internal p99), then compact cells (8 B + style table) if
   profiling still shows parse/memory traffic dominant; E8 (util-clamp hint) is a candidate.
   Formal proofs wait on blocker 5 (`/nt-prove` skill has the procedure).

## Next actions (M1/M2 carry-over)
1. M1.4 gate: independent reviews DONE (see task above); only the owner interactive check is left. Then M2 (X11, keybindings config, mouse reporting, OSC 8/52/133, search, reflow, combining marks) and M3 startup/memory work (fontconfig cost, double font open, idle buffer release).
2. Unblocked meanwhile: M2 core items (combining marks, reflow, mouse modes, OSC 8/52/133, search API), M5 agent adapter core (process/worktree management, verified with Claude Code), M9 plugin C ABI (dlopen).

## Work log
- 2026-12-05 M0 (lead): environment inventory, ADR-0001..0005, PTY ceiling baseline. Commit 75faf58.
- 2026-12-05 M1 (lead + nt-terminal worktree): interface 9d6d9be; pty/headless 297783d; config c9b9a5a; render cba0bdf; layout 0966a81; core merged c9720a7 after lead review (parser state machine reviewed line-by-line); integration fixes (inherited-fd leak found by CTest, dash printf escapes); DEC graphics charset. Reviewer verdict: lead review only; independent nt-qa/nt-security review pending for M1 gate.
- 2026-12-05 M3 (lead): E1–E5 + kitty drain comparison, commits d25b571..34daf56; gates gcc/clang debug+ASan/UBSan green each commit, fuzz 60 s clean after grid change, TSan GUI clean after E5.
- 2026-12-05 M1.3 (lead): GUI d8b575d; owner installed Wayland/font dev packages; bugs found+fixed during bring-up: configure-before-assign crash, oversized colour emoji, monochrome emoji preference, Wayland global leaks (ASan). Baselines in docs/benchmarks/m1/RESULTS.md.
- 2026-12-06 M3 (lead + nt-security reviewer): E6 arena, F1 combining marks, startup/PSS re-run, bench_render + core-type methodology, skills nt-benchmark/nt-optimize/nt-prove, review fixes 184fb86. Gates gcc/clang debug+ASan/UBSan green; fuzz 60–90 s clean after each grid change.
- 2026-12-06 (lead): E7 fuzz clean; L5 (`nt_font_quiesce` before re-open) and I4 (inline validation if thread creation fails) fixed. Gate: gcc/clang debug, sanitize, release all 7 tests, 0 warnings; TSan bench_render with CJK+emoji fallback clean.
- 2026-12-06 M1.4 (lead + nt-security + nt-qa worktree): independent review, fixes 460e31a, 6325407, a46545c; QA tests 2180f0a. The QA worktree `.claude/worktrees/agent-a00e1057b861c9a94` is merged and can be removed (owner approval).
- 2026-12-06 A2/A3 (lead + nt-security review): 5d94261, 8afab3e (review fixes), 2a698d4 (mouse/focus/sync). Gates green at each commit.
- 2026-12-06 A3/A4 (lead): de9cd36 OSC 52, dff51d2 terminfo, 529de00 search, 331ab4c keybindings, 454125f test fix; gates green (11 suites) at each.
- 2026-12-06 A3 reflow (nt-terminal worktree + lead review): merge a9dfd52, integration a6f4e64; gate green, fuzz clean, core A/B neutral.
