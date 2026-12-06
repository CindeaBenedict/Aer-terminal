# ADR-0005: Dependencies, licensing triage and build
Status: Proposed (M0) — awaiting owner approval. **Not legal advice; licence entries are from maintainer knowledge and must be verified against each project's COPYING before any distribution.**

## Runtime dependencies
| Library | Use | Milestone | Licence (to verify) | Installed here |
|---|---|---|---|---|
| libwayland-client | Wayland protocol | M1 | MIT | runtime 1.24.0 only; **no -dev** |
| wayland-protocols + wayland-scanner | xdg-shell, later fractional-scale/viewporter | M1 (build-time) | MIT | **missing** |
| libxkbcommon | keymaps, compose | M1 | MIT/X-style | runtime 1.13.1 only |
| FreeType | glyph rasterization | M1 | FTL (BSD-style with credit) or GPLv2 — choose FTL | runtime 2.14.2 only |
| fontconfig | font discovery/fallback | M1 | MIT/HPND-style | runtime 2.17.1 only |
| HarfBuzz | shaping, ligatures | M2 | MIT ("Old MIT") | runtime 12.3.2 only |
| libxcb (+xkbcommon-x11) | X11 backend | M2 | MIT/X | runtime only |
| Unicode data tables | width/grapheme | M1/M2 | Unicode License v3 (permissive) | generate own tables at build time |

Rejected: GTK/Qt/SDL (contract), libdecor (GTK plugin on GNOME), libvterm/VTE as dependencies (we own the engine; VTE is LGPL), pixman for M1 (not needed yet), utf8proc (own generated tables are smaller; revisit if tables become costly).

## Reference-only projects (read docs/behaviour, never copy code)
foot (MIT), st (MIT/X), Alacritty (Apache-2.0), Ghostty (MIT), WezTerm (MIT), kitty (GPL-3.0), VTE/GNOME Terminal (LGPL/GPL), Diri (AGPL — do not copy). Installed locally for comparison: kitty 0.45.0, GNOME Terminal 3.58 (VTE 0.84), Ptyxis 50.1, tmux 3.6. Missing: foot, Alacritty, Ghostty, st, WezTerm, xterm, vttest.

## Build
CMake ≥ 3.20 + Ninja, `C_STANDARD 17`, `C_EXTENSIONS OFF` with `_GNU_SOURCE`/`_POSIX_C_SOURCE` defined explicitly where needed. Warnings: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wvla -Wformat=2 -Wnull-dereference` (warnings investigated, `-Werror` in CI presets only). Release: `-O2`, `-fstack-protector-strong -D_FORTIFY_SOURCE=3`, PIE, `-Wl,-z,relro,-z,now`; never `-march=native` in the generic build. Targets: `nt_core` (static, pure: parser/grid/unicode, no platform headers), `nt_pty`, `nt` (executable). Tests via CTest; fuzz targets behind `-DNT_FUZZ=ON` (clang libFuzzer verified working). `tools/air-check.sh` remains the single gate entry point.
