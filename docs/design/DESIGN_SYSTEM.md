# aer design system

**aer — Nothing unnecessary.**

aer combines Swiss typographic discipline with a refined native look. The terminal is always the
subject; the chrome is quiet and exact, and it disappears when it is not being used.

This document is the reference for every interface surface. Values here are implemented in
`src/render/theme.c` (colours) and `src/app/gui.c` (metrics). Change them here first.

## Principles
1. **The terminal is primary.** The chrome takes the minimum space and uses lower contrast than the
   text. Panels open on demand and close without residue.
2. **Grid and alignment.** Every element sits on a 4 px logical grid. Left edges align across
   regions: sidebar text, tab text and terminal padding share a common inset.
3. **Asymmetric balance.** Navigation and identity sit on the left; window controls sit on the
   right; the middle stays empty as a drag area.
4. **One accent.** Swiss red marks only the current item and destructive hover. It never appears
   as decoration.
5. **No fake controls.** A control appears only when the feature behind it works.
6. **Performance is a design constraint.** Nothing animates continuously. Surfaces are flat fills
   and cached glyphs. Effects come from the compositor (window opacity), not from per-frame blur.

## Colour
| Token | Dark | Light | Use |
|---|---|---|---|
| `bg` | #101114 | #F8F9FA | terminal background |
| `surface` | #181A1F | #E9EAED | window frame: title bar, tab strip, sidebar |
| `surface_raised` | #22242A | #FFFFFF | hover, current item, popovers, settings panels |
| `border` | #343740 | #D5D8DE | hairlines, pane gaps |
| `text` | #F2F3F5 | #17181C | primary text |
| `text_muted` | #9297A3 | #626873 | secondary text, inactive tabs, key hints |
| `accent` | #FF3038 | #D52B27 | current-item indicator, focus, destructive hover |
| `accent_text` | #101114 | #FFFFFF | text and icons on `accent` (≥ 4.5:1) |
| `fg` (terminal) | #DFE1E6 | #17181C | default terminal text (a step softer than UI text in dark) |

Terminal ANSI palettes are separate from these interface tokens. `tests/render/test_render.c`
enforces these contrast floors for both themes:
- `fg` on `bg` ≥ 7:1;
- UI `text` ≥ 7:1;
- `text_muted` ≥ 4.5:1;
- `accent_text` on `accent` ≥ 4.5:1;
- ANSI 1–7 and 9–15 ≥ 4.5:1 on `bg`.

## Metrics (logical px; × display scale)
- **Spacing scale:** 2, 4, 6, 8, 12, 16, 24, 32.
- **Radii:** 2 (indicators), 6 (rows, buttons), 8 (tabs, panels).
- **Title bar:** 36 high, no bottom hairline. Left to right: app icon, settings button (36), tabs,
  new-tab "+", menu button (36); window buttons (40) on the right.
- **Tabs:** fully rounded pills (radius = half their 24 px height; after kitty's round powerline
  style), 96–220 wide with 3 px gaps, no dividers. The current tab is the one `accent` pill with
  `accent_text`; others are `surface_raised` pills with `text_muted`; hover uses `selection`.
  The label is "N  title" (kitty's index style), with "N·P" when the tab has P panes.
- **Sidebar:** docked on the right, 240 wide: a rounded card (radius 12, 1 px `border` edge,
  `surface_raised`) that ends after its content, on the `surface` frame. Sections (Tabs, Panes,
  Layouts) are separated by hairlines. Rows are font height + 12, radius 8 when hovered or current.
- **Layouts:** four Snap-style thumbnails (columns, rows, grid, main and stack) drawn as zones;
  on hover the zones turn `accent` and the caption shows the name and its shortcut
  (`ctrl+alt+1..4`; next layout `alt+shift+space`).
- **Hairlines:** 1 device px minimum.
- **Hit targets:** at least 28 × 28 logical, larger than the drawn mark.

## Typography
- **Terminal:** the configurable monospace family and size (`font.family`, `font.size`).
- **Interface:** labels currently use the terminal face (monospace) at the terminal size. A
  proportional system sans for the interface is planned (B6) and measured before adoption:
  it needs per-glyph advances and a two-family font-match cache so startup does not re-match.
- **Section headings:** sentence case, `text_muted`.
- **Labels:** sentence case, no trailing punctuation.
- **Key hints:** in the binding's own syntax, `text_muted`, right-aligned, shown only when they fit.

## Iconography
Geometric strokes about 1.2 device px wide (scaling with the display), drawn as vectors (lines and
rounded rectangles) on a 16-logical-px box, in `text` or `text_muted`:
≡ menu, + new, × close, − minimise, □ maximise. The aer app icon is the only raster image.

## Interaction states
| State | Treatment |
|---|---|
| Rest | no fill; secondary text |
| Hover | `surface_raised` rounded fill (radius 6); primary text |
| Current | `surface_raised` fill plus a 3 px accent bar (sidebar) or a 2 px accent line (active tab) |
| Pressed | same as hover; the action fires on release inside the target |
| Focus (keyboard) | 1 px `focus_ring` outline around the target |
| Destructive hover | `danger` fill, `accent_text` icon (window close) |
| Selected / on | segmented control: raised segment with hairline; switch: `accent` track, `accent_text` knob |
| Disabled | not shown (no fake controls) |

## Settings page
- A tab in the strip, opened with the title-bar sliders button, `ctrl+comma` or the sidebar.
- Left: search field and pages (General, Appearance, Typography, Keybindings, Performance,
  Privacy, About), drawn like the sidebar. Right: the page, at most 820 logical px wide, starting
  40 px from the navigation (asymmetric). Each page opens with a 24 × 2 px accent rule above a
  bold heading and one muted sentence.
- Each setting row: label (`text`) and help (`text_muted`) on the left, the control right-aligned,
  a hairline below. "Reset" appears only when the setting is present in the config file.
- Controls: switch (BOOL), segmented control (ENUM), stepper (INT/NUM; 1, 0.5 or 0.05 steps), text
  field (STR/KEYS; Return commits, Escape cancels). Chords are checked against the keymap before
  writing: unknown keys and chords already bound elsewhere are rejected with a message.
- Header actions: Open config file (the editor in a new tab; saving applies live), Reload,
  Reset all (two-step: the first activation arms it and turns it `danger`).
- Keyboard: type to search, arrows or Tab between rows, Left/Right change a value, Space/Return
  activate, Delete resets a row, Page Up/Down change page, Escape clears search or cancels.
- Every change is validated, written to the file (comments kept, atomic) and applied live; the
  page itself re-renders in the new theme at once (the live preview).

## Materials
"Liquid glass" in aer means restraint:
- layered flat surfaces (`bg` < `surface` < `surface_raised`) and crisp 1 px hairlines;
- the optional window opacity setting, composited by the compositor;
- no blur passes, no shaders, no animated gradients.

## Motion
None by default. State changes are instant. Any future motion must be under 120 ms, must respect
reduced motion, and must not run a render loop while idle.

## Accessibility
- WCAG AA contrast for text, enforced by tests.
- Hit targets of at least 28 logical px.
- HiDPI: every metric scales from logical px with the display scale.
- Every pointer action also has a keyboard binding (configurable under `[keybindings]`).

## Surfaces: status
| Surface | Status |
|---|---|
| Title bar: app icon, menu, tabs, new tab, settings, window controls | implemented (A3/A4/A7/B2/B3) |
| Sidebar: tabs, settings, pane actions, tiling presets | implemented (A7/B3) |
| Splits and tiling: presets, auto-tile, drag dividers, zoom | implemented (A4/A7) |
| Tab drag-reorder, move-tab keys, tab and pane context menus (pointer and keyboard) | implemented (B2) |
| Settings tab | implemented (B3); see below |
| System appearance (follow the desktop's dark/light) | not built: needs the XDG desktop portal over D-Bus; no D-Bus client yet |
| Import/Export of settings | not built: no native file chooser without the portal; "Open config file" covers manual copy |
| Profiles, workspaces, plugins, agents, local models, remote devices | not in Settings until each subsystem exists (no fake controls) |
| Focus mode: title bar and sidebar hidden (ctrl+shift+Return, sidebar, pane menu) | implemented (B4) |
| Tab strip with server decorations: shown only with 2+ tabs (Settings counts) | implemented (A3/B4) |
| Agent workspace | design below; **not built**. Needs the external-agent orchestrator (nt-orchestrator) |
| Compute: hosts, SSH, cloud workstations, QR pairing | design below; **not built**. Needs the remote protocol (nt-remote); cloud is out of scope |

## Future surfaces (design only, not implemented)
**Agent workspace** (opened from the sidebar once the orchestrator exists). A tab whose left column
lists agent sessions and whose right side is the selected agent's live terminal.
- Each session row shows the agent CLI and model, the worktree and branch, and a state:
  running (accent dot), waiting for approval (outlined dot plus count), completed (check),
  failed (cross). States come only from the orchestrator's real process and exit status;
  progress is never estimated.
- Approvals appear as a review panel: the command or diff, then approve or deny.
- Git diffs use the terminal font with the theme's green and red.
- Resource usage (CPU, RSS) comes from /proc for the agent process tree.

**Compute.** A host list: local machine, SSH hosts, paired devices.
- Each host row shows identity, connection state, and CPU, RAM and GPU when the host reports them.
- Pairing uses a QR code shown in-window, through nt-remote's authenticated protocol.
- Cost estimates appear only for providers that report them. No cloud infrastructure is built.
