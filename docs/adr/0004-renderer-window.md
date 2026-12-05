# ADR-0004: CPU renderer and Wayland window
Status: Proposed (M0) — awaiting owner approval

## Decision
- **Direct libwayland-client + xdg-shell** (protocol code generated at build time by `wayland-scanner` from `wayland-protocols` XML). No toolkit.
- **wl_shm CPU buffers**, XRGB8888 (ARGB8888 only if transparency is configured). Buffer pool of 2, growing to 3 only if the compositor still holds both; a buffer is never written until `wl_buffer.release`. Buffers come from `memfd_create` with `F_SEAL_SHRINK`.
- **Damage-driven**: render only dirty rows; `wl_surface.damage_buffer` per dirty row span; previous-frame damage is copied forward when switching buffers.
- **Frame pacing**: draw only on `wl_surface.frame` callback when the terminal is dirty. No redraw timer; cursor blink off by default.
- **Glyphs**: fontconfig for discovery, FreeType for rasterization to 8-bit coverage masks (grayscale AA; LCD subpixel later if requested). Glyph cache: open-addressed hash keyed by (code point, style) → slot in an atlas of fixed-height cell slots. Own alpha-blend loop; pixman not needed for M1. Shaping/ligatures (HarfBuzz) deferred to M2.
- **Scaling**: integer `wl_surface.set_buffer_scale` using `wl_surface.preferred_buffer_scale` (wl_compositor v6) with `wl_output` fallback in M1; `wp_fractional_scale_v1` + `wp_viewporter` in M2.
- **Decorations**: GNOME/Mutter (the owner's compositor) has historically not offered server-side decorations via `xdg-decoration`; verify at runtime. Use SSD when `zxdg_decoration_manager_v1` is advertised; otherwise draw a **minimal own client-side titlebar** (title, close, drag via `xdg_toplevel.move`, edge resize via `xdg_toplevel.resize`). libdecor is rejected: on GNOME it loads a GTK plugin into our process.
- **Input**: `wl_keyboard` keymap fd → xkbcommon; key repeat via `timerfd` using compositor-provided rate/delay; `wl_pointer` for focus/titlebar in M1, selection in M2.
- **GPU**: none in M1. Considered only in M3 if CPU profiling at 2560×1600 shows the renderer misses frame budget.

## Risks
HiDPI laptop panel (2560×1600) makes full-window repaints ~16 MiB/frame; damage tracking is mandatory, not an optimization. Hybrid Intel/NVIDIA GPU irrelevant for wl_shm but relevant for M3 GPU work. Headless tests cannot prove compositor behaviour; M1 requires a real GNOME session check.
